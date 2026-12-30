# Arx Fatalis on the Xbox (Dev Mode)

[Arx Libertatis](https://arx-libertatis.org), the open source version of Arkane's *Arx Fatalis* (2002), running on an Xbox One or Series console in Dev Mode: full HD at 60 frames per second on an Xbox One S, with controls made for the controller.

**You bring your own copy of the game.** Nothing from the game is in here, and there is no ready-made package.

![Menu](screenshots/menu.jpg)
![A spell](screenshots/spell.jpg)
![Character](screenshots/character.jpg)

## What is new compared with Arx Libertatis

- a Direct3D 11 renderer next to the OpenGL one
- controller support, modelled on the original Xbox version, with tutorial messages that name the controller's buttons
- a small stand-in for SDL 2, so that the game runs as an Xbox app
- the game's data can stay on a USB drive

## Controls

| Button | What it does |
|---|---|
| Left stick / right stick | move / look |
| Left stick click (hold) / right stick click | crouch / crawl |
| A | take, use, talk; carries large objects |
| B | draw or put away your weapon, close books |
| X (hold) + D-pad | draw runes; X again casts |
| Y | prepare a spell |
| LT / RT | jump / attack (hold to charge) |
| D-pad left/right, down, up | pick in the quick inventory, close it, drop the item |
| LB / RB | your item shortcuts |
| View / Menu | bag, then book / main menu |

## Build it

You need Windows 10 or 11, [Git for Windows](https://git-scm.com), Visual Studio with the C++ tools and a Windows 11 SDK, PowerShell 7, Python 3.12 or newer, about 10 GB of space, and *Arx Fatalis* for the PC (Steam or GOG). Arx Libertatis may be installed over it. In Git Bash:

```
bash setup.sh
GAME="C:/Games/Arx Fatalis" bash build.sh 1.0.0.0
```

`setup.sh` fetches Arx Libertatis and the libraries. `build.sh` makes `build/arx.exe` for the PC and `out/arx.msix` for the Xbox. The package holds a few small files from your game, so **keep it to yourself**.

## Put it on the Xbox

1. On a USB drive (NTFS), make a folder `ArxFatalis` and copy the `.pak` files from your game folder into it. Plug it into the console.
2. Install `out/arx.msix` with the Xbox Device Portal, or with `python xbox/deploy.py <address of your Xbox> install out/arx.msix 1.0.0.0`.
3. Start *Arx Libertatis* from Dev Home. Use a higher version number for each new install.

Saves stay on the console, in the app's own folder.

## Known limits

- Tested on an Xbox One S with scripted input: menu, new game, the first rooms, picking up items, saving and loading. Fights, shops and long play are not tested yet.
- Only English was tested.

## Licence

[GNU GPL version 3](LICENSE) or later with the additional terms of the Arx Fatalis source release, the same as Arx Libertatis. The engine is the work of [the Arx Libertatis team](https://github.com/arx/ArxLibertatis/blob/master/AUTHORS) and Arkane Studios. This is an unofficial project, not connected to them, Arkane or Microsoft. *Arx Fatalis* belongs to its owners. The Xbox part was made with a lot of help from Claude, an AI by Anthropic.
