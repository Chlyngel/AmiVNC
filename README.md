# AmiVNC 1.2

A fast, self-contained **AmigaOS & macOS Screen Sharing VNC Viewer** (`-noixemul`) including both a universal **68000** binary (`AmiVNC`) and a **68040-optimized** binary (`AmiVNC.040`), with **Workbench GadTools GUI**, **AmigaShell CLI**, **native planar (`WritePixelArray8` + 2×2 Bayer dithering)**, and **CyberGraphX / Picasso96 RTG** hardware-accelerated rendering.

**Hardware Verified:** Tested and verified on a real **Amiga 4000 (68060 + MNT ZZ9000 RTG/Ethernet)** as well as Amiberry/UAE.

## macOS Screen Sharing Compatibility (`RFB 003.889`)

Built-in macOS Screen Sharing (`screensharingd`) differs from standard Linux/Windows VNC servers in three critical ways that `AmiVNC 1.1` handles natively:
1. **Apple Remote Desktop Authentication (`Security Type 30`)**: Log straight into any Mac using your normal **macOS account Username & Password** (1024-bit Diffie-Hellman + MD5 + AES-128-ECB) without needing to enable a legacy VNC password on the Mac. (If you leave `Mac User` blank, `AmiVNC` falls back to legacy VNC Password `Type 2`.)
2. **Automatic 16-bit / 32-bit Wire Format**: macOS `screensharingd` drops connections that request 8-bit `BGR233` (`"Only 16 or 32 bit pixels supported"`). When `AmiVNC` detects a Mac server, `8-bit Fast` mode automatically negotiates 16-bit `RGB555` over the network while still storing compact 1-byte pixels in Amiga RAM.
3. **`ZRLE` Compression & Automatic Retina Downscaling**: Includes streaming `ZRLE` (`zlib` Encoding 16,constant 20 KB decode buffer) plus **`Auto` / `1:1` / `1:2` / `1:4` / `1:8`** pre-scaled framebuffer storage so 1080p, 1440p, 4K, and 5K Retina Mac desktops render fast and fit comfortably inside Amiga RAM.

## Usage

### Workbench GUI Mode

Double-click **`AmiVNC`** on Workbench (or run `AmiVNC` from Shell):
- Enter **Host/IP** (e.g. `192.168.1.216`), your **Mac User** and **Pass** (or leave blank to be prompted on connect), and click **Connect**.
- Choosing **Custom Screen** in **Display** (or clicking **Mode...**) opens the AmigaOS **ASL ScreenMode Requester** listing all Workbench & RTG (8–32 bit ZZ9000 / Picasso96 / CyberGraphX / PAL / NTSC / AGA / DBLPAL / Multiscan) screen modes.
- Click **Save Prefs** to save your host, username, color mode, scale, and selected screen mode to `PROGDIR:AmiVNC.cfg`.

### AmigaShell / CLI Mode

```text
AmiVNC                                        Open GadTools Connection GUI
AmiVNC <user>@192.168.1.216                   Connect to Mac with macOS username
AmiVNC 192.168.1.216 USER <user> 16BIT        Connect in 16-bit HighColor mode
AmiVNC 192.168.1.216 USER <user> 24BIT SCREEN Open dedicated RTG/AGA screen
AmiVNC 192.168.1.10 -w vncpass                Connect to standard VNC server (Type 2)
```

## Building & Testing

```sh
make clean && make && make test
```
