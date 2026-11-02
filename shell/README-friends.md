# Lost Planet Combined: how to set it up

You need your own copies of **Lost Planet 2** and **Lost Planet: Extreme Condition** on Steam. Lost Planet Combined doesn't come with any game files: it uses yours. Your Steam games stay exactly as they are. You only copy from them.

## 1. Find your game folders

In Steam, for each of the two games:

1. Right-click the game in your Library.
2. Choose **Manage**, then **Browse local files**.
3. A folder opens. That's the game's folder.

Lost Planet 2's folder is usually called `Lost Planet 2`. Lost Planet 1's is called `lost planet extreme condition`.

## 2. Copy the folders

Put the Lost Planet Combined folder somewhere with plenty of space, for example `C:\Games\LostPlanetCombined`. Lost Planet 2 alone takes about 13 GB. Plan for about 25 GB in total.

Avoid OneDrive, Desktop and Documents, because OneDrive can keep files online only. Also don't put it inside your Steam folder.

Copy **whole folders**, not single files:

| From | What to copy | Where to put it |
|---|---|---|
| Lost Planet 2's folder | **everything inside it**: the `nativePC` folder, `LP2DX11.exe`, `xlive.dll` and the rest | `LostPlanetCombined\game` |
| Lost Planet 1's folder | **everything inside it** | `LostPlanetCombined\lp1` |

Use **Copy** and **Paste** (Ctrl+C, Ctrl+V). Don't drag the files: dragging on the same drive *moves* them out of your Steam folder.

When you're done, `LostPlanetCombined\game` should hold `LP2DX11.exe` and a `nativePC` folder. The `nativePC` folder should hold `arcLp2Xml`, `arcXmlTmpPC`, `sound`, `sa`, `movie`, `etc`, `flash`, `system`, `KazShader11`, `tool` and `effect`. These are the folders the game reads from in our tests so far. Copy the whole thing anyway. Once we know exactly which files the game uses, a later version will trim the copy down.

## 3. Start it

Double-click **LostPlanetCombined.exe**.

It checks everything first. If something is missing or wrong, a window tells you exactly what and how to fix it. Fix it, then click **Check again**. When everything is there, the game starts.

The first start will take a while once the setup step is in: it prepares your Lost Planet 2 program and converts the Lost Planet 1 levels. Later starts are quick. *(In this early version the setup step isn't built yet. Chris sets your copy up for you for now.)*

## If something goes wrong

- **Your antivirus complains:** Lost Planet Combined changes how the game runs, and some antivirus programs don't like that. Allow the `LostPlanetCombined` folder in your antivirus.
- **"DirectX" or a missing DLL:** run `DXSETUP.exe` from `LostPlanetCombined\game\directx_Jun2010`.
- **Anything else:** send Chris the file `LostPlanetCombined.log` (next to `LostPlanetCombined.exe`), plus `LPC.log` and the `crash` folder from `LostPlanetCombined\game`.
