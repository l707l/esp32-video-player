# ESP32 Video Player — Enhanced Fork

Forked from [thelastoutpostworkshop/esp32-2432S028_video_player](https://github.com/thelastoutpostworkshop/esp32-2432S028_video_player)  
Board: ESP32-2432S028 "Cheap Yellow Display" (CYD) 240x320 ILI9341  
Target: ESP32-S3 with ST7735 (pocket board)

---

## What's Different vs Original

| Feature | Original | This Fork |
|---------|----------|-----------|
| Menu system | No (auto-loop only) | Full menu with file list |
| Button skip | Only BOOT button | BOOT to play, future UP/DOWN |
| Progress bar | None | Live FPS + frame counter |
| SPI buses | Shared display+SD | Separate SPI (less glitches) |
| Buffer alloc | Fixed sizes | Dynamic with fallback |
| Error recovery | Hangs on error | Returns to menu |
| Board detection | Hardcoded CYD | Configurable for CYD/Pocket/other |
| Compilation | Arduino IDE only | PlatformIO + Arduino IDE |

---

## Hardware

### Supported Boards

**ESP32-2432S028 (CYD) — 2.8" 240x320 ILI9341**
```
Display: DC=2, CS=15, SCK=14, MOSI=13, MISO=12
SD Card: CS=5, MISO=19, MOSI=23, SCK=18
Backlight: GPIO21 (or GPIO27 on some variants)
Button: GPIO0 (BOOT)
```

**ESP32-S3 Pocket (our board) — 0.96" 80x160 ST7735**
```
Display: CS=10, DC=9, RST=8, MOSI=11, SCLK=12
Backlight: GPIO38
```

---

## Project Structure

```
esp32-video-player/
├── src/
│   └── main.cpp              # Enhanced player (PlatformIO)
├── convert_video.sh          # Bash converter script
├── convert_esp32.py          # Python converter (advanced)
├── platformio.ini            # PlatformIO config
├── MjpegClass.h              # Original MJPEG decoder wrapper
└── README.md                 # This file
```

---

## Quick Start

### 1. Install dependencies

**PlatformIO** (if using the code):
```bash
pip install platformio
```

**FFmpeg** (for video conversion):
```bash
# Linux/WSL
sudo apt install ffmpeg

# macOS
brew install ffmpeg
```

### 2. Convert a video

```bash
# Python (recommended)
python3 convert_esp32.py input.mp4 -w 240 -h 320 -f 15

# Or bash script
./convert_video.sh input.avi output.mjpeg

# Batch mode
python3 convert_esp32.py /path/to/videos --batch -o ./output
```

### 3. Prepare SD card

```
/sd/
└── mjpeg/
    ├── video1.mjpeg
    ├── video2.mjpeg
    └── video3.mjpeg
```

### 4. Flash to ESP32

```bash
# PlatformIO
cd esp32-video-player
pio run --target upload

# Or copy .ino to Arduino IDE
# Board: ESP32 Dev Module
# Install libraries: Arduino_GFX, JPEGDEC
```

---

## Video Conversion Settings

### For CYD 240x320 @ 15fps

| Quality | Est. size/min | Use case |
|---------|---------------|----------|
| 90% | ~8MB/min | High quality, short clips |
| 80% | ~5MB/min | Balanced |
| 70% | ~3MB/min | Long videos on small SD |

### Recommended settings

```bash
# Short high-quality clip
python3 convert_esp32.py clip.mp4 -q 90 -f 15 -b 2000

# Long video for limited SD space
python3 convert_esp32.py movie.mp4 -q 70 -f 10 -s 500

# Rotate for portrait mode
python3 convert_esp32.py video.mp4 -r 90  # 90° rotation
```

---

## Features

### Menu Mode
- Shows all videos in /mjpeg folder
- Highlighted current selection
- File count display

### Playback
- Full-screen MJPEG playback
- Live FPS counter
- Progress bar
- Button press skips to next video (or returns to menu)

### Error Handling
- SD card mount failure → shows error message
- No videos found → instructions on screen
- File read error → continues to next

---

## Memory & Performance

```
CYD (240x320):
  JPEG buffer: ~150KB (width * height * 2)
  Output buffer: ~20KB (DMA-capable)
  Optimal FPS: 15-20

ESP32-S3 Pocket (80x160):
  Smaller buffers, can push 25-30fps
  Display is portrait orientation
```

---

## Troubleshooting

### Display shows nothing
- Check BL_PIN (try 21, 27, or 38 for your board)
- Try 40MHz SPI speed: `#define DISPLAY_SPI_SPEED 40000000L`
- Some CYD models need `gfx->invertDisplay(true);`

### SD card fails
- Verify CS, MOSI, MISO, SCK pins match your board
- Try lower SPI speed: `#define SD_SPI_SPEED 40000000L`
- Check SD card is formatted FAT32

### Video playback is choppy
- Lower FPS: `-f 10`
- Lower quality: `-q 70`
- Reduce video resolution
- Use shorter videos

### "No videos found"
- Ensure folder is named `/mjpeg` (exact case)
- Files must have `.mjpeg` extension
- SD card must be FAT32 formatted

---

## Links

- Original project: https://github.com/thelastoutpostworkshop/esp32-2432S028_video_player
- Arduino_GFX library: https://github.com/moononournation/Arduino_GFX
- JPEGDEC library: https://github.com/bitbank2/JPEGDEC

---

*Enhanced by Nyx ⚡ — 2026-04-19*