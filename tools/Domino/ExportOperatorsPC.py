"""IDAPython, PC IDB (AC4BFSP.exe): every DominoOperator class with its DominoPort members, written to Operators.json
next to this script (or DOMINO_OUT). See MakeDirectionTable.py.

Same descriptor scan as Catalog.cpp: a ClassDescriptor in .data has its name pointer at +0xC and CRC32(name) at +0x14,
properties (0x20 bytes each, count at +0x54) have their id at +4, TypeData at +8 and the offset in bits 18-31 of +0x10.
"""

import json
import os
import zlib

import ida_bytes
import idc

DESCRIPTOR_START, DESCRIPTOR_END = 0x2743000, 0x2ABD814
NAME_START, NAME_END = 0x1E3A69C, 0x2743000
DOMINO_OPERATOR = 0x3A4FAB15
DOMINO_PORT = 0x49BA9EDD
TYPE_OBJECT = 19

OUT = os.environ.get("DOMINO_OUT") or os.path.dirname(os.path.abspath(globals().get("__file__", "Operators.json")))


def scan():
    classes = {}
    address = DESCRIPTOR_START
    while address + 0x58 < DESCRIPTOR_END:
        name_pointer = ida_bytes.get_dword(address + 0xC)
        if NAME_START <= name_pointer < NAME_END:
            name = idc.get_strlit_contents(name_pointer, -1, 0)
            if name and len(name) < 128 and all(0x20 <= c < 0x7F for c in name):
                class_id = ida_bytes.get_dword(address + 0x14)
                count = ida_bytes.get_word(address + 0x54)
                if (zlib.crc32(name) & 0xFFFFFFFF) == class_id and class_id not in classes and count < 2048:
                    properties = []
                    base = ida_bytes.get_dword(address)
                    for i in range(count):
                        p = base + i * 0x20
                        type_data = ida_bytes.get_qword(p + 8)
                        properties.append((ida_bytes.get_dword(p + 4), type_data & 0xFFFFFFFF, (type_data >> 48) & 0x3F,
                                           (ida_bytes.get_dword(p + 0x10) >> 18) & 0x3FFF))
                    classes[class_id] = (name.decode(), ida_bytes.get_dword(address + 0x10), properties)
        address += 4
    return classes


def chain(classes, class_id):
    out = []
    while class_id in classes and class_id not in out:
        out.append(class_id)
        if class_id == DOMINO_OPERATOR:
            return out
        class_id = classes[class_id][1]
    return None


def main():
    classes = scan()
    operators = {}
    for class_id, (name, parent, properties) in classes.items():
        parents = chain(classes, class_id)
        if not parents or class_id == DOMINO_OPERATOR:
            continue
        ports = []
        for owner in reversed(parents):
            for (property_id, type_id, type_, offset) in classes[owner][2]:
                if type_ == TYPE_OBJECT and type_id == DOMINO_PORT:
                    ports.append({"id": "%08X" % property_id, "off": offset})
        operators[name] = {"id": "%08X" % class_id, "ports": ports}
    path = os.path.join(OUT, "Operators.json")
    json.dump(operators, open(path, "w"), indent=1)
    print("%d classes, %d operators -> %s" % (len(classes), len(operators), path))


main()
