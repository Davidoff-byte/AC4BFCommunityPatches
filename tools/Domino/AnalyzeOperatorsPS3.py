"""IDAPython, PS3 IDB (scimitar_final.elf, has symbols): how each operator's code uses its ports and data. Reads
Operators.json (ExportOperatorsPC.py) and writes Accesses.json and DataClasses.json next to this script (or DOMINO_OUT).
See MakeDirectionTable.py.

The operator's vtable (from its constructor, InplaceConstructor or destructor) gives OnActivate (+0x40), OnExecute
(+0x44) and OnDeactivate (+0x48), each an OPD entry. The functions are looked up through the vtable and not by name
because the linker folded identical ones (NopOperator::OnExecute is FuseOperator::OnExecute).

Each function is walked instruction by instruction (following branches, jump tables and tail calls) with register tags:
ret (the DominoResult, r3), this (the operator, r4), data (DominoOperatorData, r6) and port (the activated port, r7),
plus this+N / data+N for addi results. Events:
    in      this+N compared with the port
    out     this+N stored to DominoResult::m_TriggeredPort (ret+4)
    store   this+N stored anywhere else
    dread / dwrite      load / store at data+N
    dref:<r>:<callee>   data+N passed in register r to a call
Calls that get this, data or the result are followed (3 levels). r14-r31 save/restore helpers are skipped.

Optional: DOMINO_LEARNED = path of cache/Domino/Learned.txt, its "Data" lines pick the data class of operators that
don't use <Operator>Data.
"""

import json
import os
import re

import ida_bytes
import ida_funcs
import ida_hexrays
import ida_name
import ida_ua
import idautils
import idc

OUT = os.environ.get("DOMINO_OUT") or os.path.dirname(os.path.abspath(globals().get("__file__", "Accesses.json")))
LEARNED = os.environ.get("DOMINO_LEARNED", "")

SAVE_RESTORE_START, SAVE_RESTORE_END = 0x1FCC000, 0x1FCE000
SLOTS = {0x40: "OnActivate", 0x44: "OnExecute", 0x48: "OnDeactivate"}
MAX_DEPTH = 3
DOMINO_OPERATOR = 0x3A4FAB15
DOMINO_OPERATOR_DATA = 0x0EC6C309
DOMINO_PORT = 0x49BA9EDD
PROPERTY_STRIDE = 40
O_REG, O_DISPL, O_IMM, O_NEAR, O_CR = 1, 4, 5, 7, 11


def signed(value):
    return value - (1 << 64) if value >= 1 << 63 else value


def tags(state, register):
    return state.get(register, set())


def is_save_restore(address):
    return SAVE_RESTORE_START <= address < SAVE_RESTORE_END


def callee_name(address):
    return (ida_name.get_demangled_name(address, 0, 0) or idc.get_func_name(address) or hex(address)).split("(")[0]


def step(address, state, events):
    """Register tag transfer and events of one non-branch instruction (and bl)"""
    insn = ida_ua.insn_t()
    if not ida_ua.decode_insn(insn, address):
        return
    mnem = idc.print_insn_mnem(address).rstrip("+-")
    ops = [o for o in insn.ops if o.type]

    def set_tags(register, value):
        if value:
            state[register] = set(value)
        else:
            state.pop(register, None)

    if mnem in ("mr", "mr.", "clrldi", "clrlwi", "extsw") and len(ops) >= 2 and ops[0].type == O_REG and ops[1].type == O_REG:
        set_tags(ops[0].reg, tags(state, ops[1].reg))
        return
    if mnem == "addi" and len(ops) == 3 and ops[1].type == O_REG and ops[2].type == O_IMM:
        imm = signed(ops[2].value)
        value = set()
        for (kind, offset) in tags(state, ops[1].reg):
            if kind in ("this", "pthis"):
                value.add(("pthis", offset + imm))
            elif kind == "ret":
                value.add(("ret", offset + imm))
            elif kind in ("data", "pdata"):
                value.add(("pdata", offset + imm))
        set_tags(ops[0].reg, value)
        return
    if mnem == "isel" and len(ops) >= 3:
        set_tags(ops[0].reg, tags(state, ops[1].reg) | tags(state, ops[2].reg))
        return
    if mnem in ("cmpw", "cmplw", "cmpd", "cmpld", "subf", "subf.", "xor", "xor."):
        registers = [o.reg for o in ops if o.type == O_REG]
        if len(registers) >= 2:
            a, b = tags(state, registers[-2]), tags(state, registers[-1])
            for x, y in ((a, b), (b, a)):
                if ("port", 0) in y:
                    for (kind, offset) in x:
                        if kind == "pthis":
                            events.append(("in", offset, address))
        if not mnem.startswith("cmp"):
            set_tags(ops[0].reg, set())
        return
    if len(ops) >= 2 and ops[1].type == O_DISPL and (mnem.startswith("l") or mnem.startswith("st")):
        displacement = signed(ops[1].addr)
        for (kind, offset) in tags(state, ops[1].reg):
            if kind in ("data", "pdata"):
                events.append(("dwrite" if mnem.startswith("st") else "dread", offset + displacement, address))
    if mnem in ("stw", "std", "stwu") and len(ops) == 2 and ops[1].type == O_DISPL:
        displacement = signed(ops[1].addr)
        base = tags(state, ops[1].reg)
        for (kind, offset) in tags(state, ops[0].reg):
            if kind == "pthis":
                to_result = any(k == "ret" and o + displacement == 4 for (k, o) in base)
                events.append(("out" if to_result else "store", offset, address))
        return
    if mnem in ("bl", "bla"):
        target = idc.get_operand_value(address, 0)
        if is_save_restore(target):
            return
        name = callee_name(target)
        for register in range(3, 11):
            for (kind, offset) in tags(state, register):
                if kind in ("data", "pdata"):
                    events.append(("dref:%d:%s" % (register, name), offset, address))
        for register in [0] + list(range(3, 13)):
            state.pop(register, None)
        return
    if ops and ops[0].type == O_REG and not mnem.startswith("st") and not mnem.startswith("b") and not mnem.startswith("cmp"):
        state.pop(ops[0].reg, None)


def follow_call(address, state, events, depth):
    """Analyzes the callee of a bl that gets the operator, its data or the result"""
    if depth >= MAX_DEPTH:
        return
    target = idc.get_operand_value(address, 0)
    if is_save_restore(target):
        return
    arguments = {r: set(state[r]) for r in range(3, 11) if r in state}
    interesting = any(("this", 0) in v or ("data", 0) in v or any(k == "ret" for (k, o) in v) for v in arguments.values())
    if interesting:
        analyze(target, arguments, events, depth + 1)


def jump_table(address):
    """Targets of a bctr: lis/addi table address, entries are int32 offsets from the table, count from the cmplwi"""
    table = count = None
    previous = address
    for _ in range(14):
        previous = idc.prev_head(previous, 0)
        insn = ida_ua.insn_t()
        ida_ua.decode_insn(insn, previous)
        mnem = idc.print_insn_mnem(previous)
        if mnem == "addi" and table is None and insn.ops[2].type == O_IMM:
            for reference in idautils.DataRefsFrom(previous):
                table = reference
        if mnem == "cmplwi" and count is None:
            count = insn.ops[2].value + 1
    if table is None or count is None or count > 256:
        return []
    targets = []
    for i in range(count):
        entry = ida_bytes.get_dword(table + 4 * i)
        if entry >= 1 << 31:
            entry -= 1 << 32
        targets.append((table + entry) & 0xFFFFFFFF)
    return targets


def merge(states, work, address, state):
    old = states.get(address)
    if old is None:
        states[address] = {k: set(v) for k, v in state.items()}
        work.append(address)
        return
    changed = False
    for k, v in state.items():
        if not v <= old.get(k, set()):
            old.setdefault(k, set()).update(v)
            changed = True
    if changed:
        work.append(address)


memo = {}


def analyze(start, initial, events, depth):
    key = (start, tuple(sorted((k, tuple(sorted(v))) for k, v in initial.items())))
    if key in memo:
        events.extend(memo[key])
        return
    memo[key] = []
    found = []
    states = {start: initial}
    work = [start]
    visits = {}
    while work:
        address = work.pop()
        visits[address] = visits.get(address, 0) + 1
        if visits[address] > 12:
            continue
        state = {k: set(v) for k, v in states[address].items()}
        while True:
            insn = ida_ua.insn_t()
            if not ida_ua.decode_insn(insn, address):
                break
            mnem = idc.print_insn_mnem(address).rstrip("+-")
            successors = None
            if mnem == "b":
                target = idc.get_operand_value(address, 0)
                function = ida_funcs.get_func(target)
                successors = []
                if is_save_restore(target):
                    pass
                elif function and function.start_ea == target and target != start:
                    if depth < MAX_DEPTH:
                        analyze(target, {r: set(state[r]) for r in range(3, 11) if r in state}, found, depth + 1)
                else:
                    successors = [target]
            elif mnem == "blr":
                successors = []
            elif mnem == "bctr":
                successors = jump_table(address)
            elif mnem == "bctrl":
                for register in [0] + list(range(3, 13)):
                    state.pop(register, None)
            elif mnem.startswith("b") and mnem not in ("bl", "bla") and insn.ops[0].type in (O_NEAR, O_CR):
                successors = [o.addr for o in insn.ops if o.type == O_NEAR] + [address + insn.size]
            elif mnem.startswith("b") and mnem.endswith("lr"):
                successors = [address + insn.size]
            else:
                if mnem in ("bl", "bla"):
                    follow_call(address, state, found, depth)
                step(address, state, found)
            if successors is not None:
                for target in successors:
                    merge(states, work, target, state)
                break
            address += insn.size
            if address in states:
                merge(states, work, address, state)
                break
    memo[key] = found
    events.extend(found)


def function_names():
    names = {}
    for address in idautils.Functions():
        name = ida_name.get_demangled_name(address, 0, 0)
        if name:
            names[name.split("(")[0]] = address
    return names


def valid_vtable(vtable):
    function = ida_bytes.get_dword(ida_bytes.get_dword(vtable + 0x44))
    return "::OnExecute(" in (ida_name.get_demangled_name(function, 0, 0) or "")


def vtable_of(names, cls):
    """The class's own vtable: the last one its constructor stores, the first one its destructor stores"""
    for function, last in (("scimitar::%s::%s" % (cls, cls), True), ("scimitar::%s::InplaceConstructor" % cls, True),
                           ("scimitar::%s::~%s" % (cls, cls), False)):
        address = names.get(function)
        if address is None:
            continue
        try:
            code = str(ida_hexrays.decompile(address))
        except Exception:
            continue
        candidates = [int(v, 16) for v in re.findall(r" = \([^;]*\)&off_([0-9A-F]+);", code)]
        for vtable in (reversed(candidates) if last else candidates):
            if valid_vtable(vtable):
                return vtable
    return None


def descriptors():
    """class id -> (name, ClassDescriptorData), from the g_<Class>ClassDescriptor pointers"""
    out = {}
    for address, name in idautils.Names():
        demangled = ida_name.demangle_name(name, 0) or name
        match = re.match(r"scimitar::g_(\w+)ClassDescriptor$", demangled)
        if match:
            data = ida_bytes.get_dword(address)
            if data:
                out[ida_bytes.get_dword(data + 0x14)] = (match.group(1), data)
    return out


def properties(descs, class_id, stop):
    """Own and inherited properties until stop: (descriptor data, id, flags, type, type id, offset)"""
    seen = set()
    while class_id in descs and class_id not in seen and class_id != stop:
        seen.add(class_id)
        data = descs[class_id][1]
        base = ida_bytes.get_dword(data)
        for i in range(ida_bytes.get_word(data + 112)):
            p = base + i * PROPERTY_STRIDE
            yield (ida_bytes.get_dword(p + 4), ida_bytes.get_dword(p), ida_bytes.get_dword(p + 8) >> 16 & 0x3F,
                   ida_bytes.get_dword(p + 12), ida_bytes.get_dword(p + 16))
        class_id = ida_bytes.get_dword(data + 0x10)


def learned_data_classes():
    out = {}
    if LEARNED and os.path.exists(LEARNED):
        for line in open(LEARNED):
            parts = line.split()
            if parts and parts[0] == "Data":
                out[int(parts[1], 16)] = int(parts[2], 16)
    return out


def data_class(descs, by_name, learned, cls):
    class_id = by_name.get(cls)
    if learned.get(class_id) in descs:
        return learned[class_id]
    seen = set()
    while class_id in descs and class_id not in seen and class_id != DOMINO_OPERATOR:
        seen.add(class_id)
        found = by_name.get(descs[class_id][0] + "Data")
        if found:
            return found
        class_id = ida_bytes.get_dword(descs[class_id][1] + 0x10)
    return None


def main():
    operators = json.load(open(os.path.join(OUT, "Operators.json")))
    names = function_names()
    descs = descriptors()
    by_name = {v[0]: k for k, v in descs.items()}
    learned = learned_data_classes()

    accesses = {}
    data_classes = {}
    missing = []
    for cls in operators:
        vtable = vtable_of(names, cls)
        if not vtable:
            missing.append(cls)
            continue
        ports = {offset: "%08X" % pid for (pid, flags, type_, type_id, offset) in properties(descs, by_name.get(cls), None)
                 if type_ == 19 and type_id == DOMINO_PORT}
        events = []
        for slot, slot_name in SLOTS.items():
            function = ida_bytes.get_dword(ida_bytes.get_dword(vtable + slot))
            if not ida_funcs.get_func(function):
                continue
            if slot == 0x48:
                initial = {3: {("this", 0)}, 5: {("data", 0)}}
            else:
                initial = {3: {("ret", 0)}, 4: {("this", 0)}, 6: {("data", 0)}, 7: {("port", 0)}}
            found = []
            analyze(function, initial, found, 0)
            where = slot_name + "@" + callee_name(function)
            for (kind, offset, address) in found:
                # ports by id (the PS3 layout differs from PC for a few operators), data by offset
                target = offset if kind.startswith("d") else ports.get(offset, "off%d" % offset)
                events.append((kind, target, where, hex(address)))
        accesses[cls] = events

        data_id = data_class(descs, by_name, learned, cls)
        if data_id:
            props = [{"id": "%08X" % pid, "flags": flags, "type": type_, "off": offset}
                     for (pid, flags, type_, type_id, offset) in properties(descs, data_id, DOMINO_OPERATOR_DATA)]
            props.sort(key=lambda p: p["off"])
            data_classes[cls] = {"class": descs[data_id][0], "size": ida_bytes.get_dword(descs[data_id][1] + 0x18), "props": props}

    json.dump(accesses, open(os.path.join(OUT, "Accesses.json"), "w"))
    json.dump(data_classes, open(os.path.join(OUT, "DataClasses.json"), "w"))
    print("%d operators analyzed, not in this build: %s" % (len(accesses), ", ".join(sorted(missing))))


main()
