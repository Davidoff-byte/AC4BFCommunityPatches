# Freedom Cry's blunderbuss in Black Flag's weapon selector (data only)

`make_mods.py` builds three ModPackages mods from your own game files. It ships no game data and patches no code.

```
py make_mods.py "<game folder>"
```

This writes `Mods\FcBlunderbuss`, `Mods\FcWheel` and `Mods\FcIcon` into the game folder; a second argument writes them somewhere else.
It needs Python 3 (standard library only), the 1.08 PC data and the Freedom Cry folder `dlc_10`. Every edit first
checks the bytes it replaces, so different data stops the build with a message instead of writing a broken mod.

| Mod | Overrides | Change |
|---|---|---|
| FcBlunderbuss | Freedom Cry's content package `0xEA8B768F5` (dlc_10) | Install mode Automatic, only the 10 addons the blunderbuss uses: action kit, anim set layers, sound packages, economy (shell pouch), gameplay settings, graph manager, action map bank, UI manager, Code Noir core and Freedom Cry's text lines |
| FcWheel | Game Bootstrap Settings `0x800` (DataPC) | In `UIWheelContext_Container`, Black Flag's own item for tool 20 gets the name "blunderbuss" (Freedom Cry's text line 40056300) and the icon `IconWeaponsDLC_Shotgun`, and is added first in the left tool row and to the Tools wheel |
| FcIcon | HUD icon library `blud` `0x17DA5B25A` (DataPC_extra) | Freedom Cry's `IconWeaponsDLC_Shotgun` image, shape, sprite and export copied from `bludDLC`, and its texture records and reference added |

`forgelib.py` reads forges and datafiles (LZO1X containers) and writes a small forge, laid out like the retail
`DataPC_TitleScreen.forge` (its GlobalMetaFile is copied from there), with every block stored.

## Tested (test copy of the game, Community Patches ModPackages)

- The three forges this script writes match the ones tested in game byte for byte, except the timestamp in the forge entry info.
- With the packs, Freedom Cry's content package loads with 10 of 10 addons active and nothing else from Freedom Cry's story layer.
- The selector shows the blunderbuss first in the left tool row, with Freedom Cry's icon, the name "blunderbuss" and the
  shell count. Picking it equips tool 20.

## Not covered by data yet

Aiming and firing need Freedom Cry's blunderbuss action blocks in the player's action kit, and the player needs the gun and
the shell pouch. Today a separate plugin does this through the game's own functions. In a run with only these three
packs (that plugin's gameplay parts off) the blunderbuss can be picked in the selector but does not aim or fire.
Other open items: the holster position on Edward's back (Edward's skeleton has no shotgun bone) and the blast volume.

Overriding `0x800` replaces the whole Game Bootstrap Settings datafile (75 MB) and `blud` replaces the HUD icon library,
so another mod that overrides either one conflicts with this one.
