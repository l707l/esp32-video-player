// ESP32 Video Player — Enhanced for Cheap Yellow Display (CYD) 240x320
// Forked from: thelastoutpostworkshop/esp32-2432S028_video_player
// Library: TFT_eSPI + JPEGDEC (classic stack for ESP32 display projects)
// Features: Menu, progress bar, FPS counter, auto-scaling, error recovery

#include <FS.h>
#include <SPI.h>
#include <SD.h>
#include <TFT_eSPI.h>
#include <JPEGDEC.h>

// ─── Default Pin Configuration (CYD ESP32-2432S028) ─────────────────────────
#ifndef BL_PIN
#define BL_PIN 21           // Backlight (some boards use 27)
#endif
#ifndef SD_CS
#define SD_CS 5             // SD card CS
#endif
#ifndef SD_MISO
#define SD_MISO 19          // SD card MISO
#endif
#ifndef SD_MOSI
#define SD_MOSI 23          // SD card MOSI
#endif
#ifndef SD_SCK
#define SD_SCK 18           // SD card SCK
#endif
#ifndef SD_SPI_SPEED
#define SD_SPI_SPEED 80000000L
#endif

// Display is on the default TFT_eSPI SPI bus (VSPI)
// TFT_eSPI default pins for ESP32: CS=5, DC=2, MOSI=23, SCK=18, RST=4

// ─── Other options ─────────────────────────────────────────────────────────────
#define MJPEG_FOLDER "/mjpeg"
#define MAX_FILES 50
#define MAX_DISPLAY_DIM 320  // Max dimension for buffer allocation

// ─── State machine ────────────────────────────────────────────────────────────
enum State { MENU, PLAYING };
static State state = MENU;
static int currentIndex = 0;
static int fileCount = 0;

// ─── File storage ──────────────────────────────────────────────────────────────
static String fileList[MAX_FILES];
static uint32_t fileSizes[MAX_FILES];

// ─── Display + SPI ───────────────────────────────────────────────────────────
static TFT_eSPI tft = TFT_eSPI();
static SPIClass sd_spi(VSPI);

// ─── Buffers for JPEG decoding ────────────────────────────────────────────────
static uint8_t* jpegBuf = nullptr;
static uint16_t* outBuf = nullptr;
static int jpegBufSize = 0;
static int outBufSize = 0;

// ─── Playback stats ───────────────────────────────────────────────────────────
static uint32_t totalFrames = 0;
static uint32_t playbackStartMs = 0;
static bool isPaused = false;

// ─── Forward declarations ─────────────────────────────────────────────────────
void drawMenu();
bool playMjpegFromFile(char* filepath);
void playVideo(int index);
int jpegDrawCallback(JPEGDRAW* pDraw);
String formatBytes(size_t bytes);
bool allocateBuffers();
void loadFileList();

// ─── Button handling (polling, non-blocking) ───────────────────────────────────
#define BOOT_PIN 0
#define DEBOUNCE_MS 300

static bool bootPressed = false;
static uint32_t lastBootPress = 0;

void updateButtons() {
    bool bootState = digitalRead(BOOT_PIN);
    uint32_t now = millis();

    if (bootState == LOW && (now - lastBootPress) > DEBOUNCE_MS) {
        bootPressed = true;
        lastBootPress = now;
    }
}

// ─── Setup ────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    delay(500);
    Serial.println("\n=== ESP32 CYD Video Player ===");

    // Backlight
    pinMode(BL_PIN, OUTPUT);
    digitalWrite(BL_PIN, HIGH);

    // TFT init
    tft.init();
    tft.setRotation(0);  // Portrait for 240x320
    tft.fillScreen(TFT_BLACK);
    tft.setTextSize(1);

    Serial.printf("Display: %dx%d\n", tft.width(), tft.height());

    // SD card on separate SPI
    sd_spi.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
    if (!SD.begin(SD_CS, sd_spi, SD_SPI_SPEED, "/sd")) {
        tft.setTextColor(TFT_RED);
        tft.println("SD CARD FAILED!");
        Serial.println("SD init failed!");
        while (1) delay(1000);
    }
    Serial.println("SD OK");

    // Allocate decode buffers
    if (!allocateBuffers()) {
        while (1) delay(1000);
    }

    // Boot button
    pinMode(BOOT_PIN, INPUT_PULLUP);

    // Load files
    loadFileList();

    // Show menu
    drawMenu();
}

void loop() {
    updateButtons();

    if (state == MENU) {
        if (bootPressed) {
            bootPressed = false;
            playVideo(currentIndex);
        }
        delay(50);
    }
    else if (state == PLAYING) {
        delay(50);
    }
}

// ─── Allocate JPEG decode buffers ──────────────────────────────────────────────
bool allocateBuffers() {
    int w = tft.width();
    int h = tft.height();

    // Output buffer: 16-bit pixels, DMA-capable
    outBufSize = w * 4;  // 4 pixels wide safety margin
    outBuf = (uint16_t*)heap_caps_aligned_alloc(16, outBufSize * sizeof(uint16_t), MALLOC_CAP_DMA);
    if (!outBuf) {
        Serial.println("ERROR: outBuf alloc failed!");
        return false;
    }

    // JPEG buffer: ~2x display area for MJPEG frames
    jpegBufSize = w * h * 2;
    jpegBuf = (uint8_t*)heap_caps_malloc(jpegBufSize, MALLOC_CAP_8BIT);
    if (!jpegBuf) {
        Serial.println("ERROR: jpegBuf alloc failed!");
        free(outBuf);
        return false;
    }

    Serial.printf("Buffers: jpegBuf=%dKB, outBuf=%dKB\n",
                  jpegBufSize / 1024, outBufSize * 2 / 1024);
    return true;
}

// ─── Load file list from SD ───────────────────────────────────────────────────
void loadFileList() {
    File root = SD.open(MJPEG_FOLDER);
    if (!root || !root.isDirectory()) {
        root = SD.open("/");
    }

    if (!root || !root.isDirectory()) {
        tft.fillScreen(TFT_BLACK);
        tft.setTextColor(TFT_RED);
        tft.setCursor(0, 20);
        tft.println("NO /mjpeg FOLDER!");
        tft.setTextColor(TFT_WHITE);
        tft.println("Create /mjpeg on SD card");
        tft.println("and add .mjpeg files");
        Serial.println("No mjpeg folder!");
        while (1) delay(1000);
    }

    fileCount = 0;
    while (fileCount < MAX_FILES) {
        File f = root.openNextFile();
        if (!f) break;
        if (!f.isDirectory()) {
            String name = f.name();
            if (name.endsWith(".mjpeg") || name.endsWith(".avi") || name.endsWith(".mp4")) {
                fileList[fileCount] = name;
                fileSizes[fileCount] = f.size();
                fileCount++;
            }
        }
        f.close();
    }
    root.close();

    Serial.printf("Found %d video files\n", fileCount);

    if (fileCount == 0) {
        tft.fillScreen(TFT_BLACK);
        tft.setTextColor(TFT_WHITE);
        tft.setCursor(0, 20);
        tft.println("NO VIDEOS FOUND!");
        tft.println("Add .mjpeg files to");
        tft.print(MJPEG_FOLDER);
        tft.println(" folder");
        while (1) delay(1000);
    }
}

// ─── Draw menu screen ─────────────────────────────────────────────────────────
void drawMenu() {
    state = MENU;
    tft.fillScreen(TFT_BLACK);
    tft.setTextWrap(false);

    // Header bar
    tft.fillRect(0, 0, tft.width(), 16, TFT_GREEN);
    tft.setTextColor(TFT_BLACK, TFT_GREEN);
    tft.setCursor(4, 3);
    tft.print("ESP32 VIDEO PLAYER");

    // File list
    int y = 20;
    int lineH = 10;
    int visible = (tft.height() - y - 12) / lineH;

    int start = max(0, currentIndex - visible / 2);
    int end = min(fileCount, start + visible);

    for (int i = start; i < end; i++) {
        if (i == currentIndex) {
            tft.setTextColor(TFT_BLACK, TFT_GREEN);
            tft.fillRect(0, y, tft.width(), lineH, TFT_GREEN);
        } else {
            tft.setTextColor(TFT_WHITE, TFT_BLACK);
        }

        tft.setCursor(4, y + 1);
        String name = fileList[i];
        if (name.length() > 20) name = name.substring(0, 17) + "...";
        tft.print(name);
        y += lineH;
    }

    // Footer
    tft.setTextColor(TFT_CYAN, TFT_BLACK);
    tft.setCursor(4, tft.height() - 10);
    tft.printf("%d/%d files", currentIndex + 1, fileCount);
}

void drawProgressBar(int x, int y, int w, int h, float progress) {
    tft.fillRect(x, y, w, h, TFT_DARKGREY);
    int pw = (int)(w * min(1.0f, progress));
    if (pw > 0) tft.fillRect(x, y, pw, h, TFT_GREEN);
    tft.drawRect(x - 1, y - 1, w + 2, h + 2, TFT_WHITE);
}

// ─── Play video ────────────────────────────────────────────────────────────────
void playVideo(int index) {
    state = PLAYING;
    totalFrames = 0;
    isPaused = false;

    String path = String(MJPEG_FOLDER) + "/" + fileList[index];
    char filepath[128];
    path.toCharArray(filepath, sizeof(filepath));

    Serial.printf("\nPlaying: %s\n", filepath);

    // Loading screen
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(TFT_GREEN);
    tft.setCursor(tft.width() / 2 - 40, tft.height() / 2 - 10);
    tft.println("LOADING...");

    File mpegFile = SD.open(filepath, "r");
    if (!mpegFile) {
        Serial.println("Open failed!");
        delay(1000);
        drawMenu();
        return;
    }
    mpegFile.close();

    playbackStartMs = millis();

    // Play MJPEG from file
    playMjpegFromFile(filepath);
}

bool playMjpegFromFile(char* filepath) {
    File mpegFile = SD.open(filepath, "r");
    if (!mpegFile) return false;

    // Read buffer (stack-based for small chunks)
    const int CHUNK = 4096;
    uint8_t readBuf[CHUNK];

    // JPEG frame buffer
    uint8_t* jpegFrame = jpegBuf;
    int frameLen = 0;
    bool inFrame = false;

    JPEGDEC jpeg;

    bool running = true;
    uint32_t lastProgressUpdate = 0;

    while (mpegFile.available() > 0 && running) {

        updateButtons();
        if (bootPressed) {
            bootPressed = false;
            running = false;
            break;
        }

        int read = mpegFile.read(readBuf, CHUNK);

        for (int i = 0; i < read; i++) {
            uint8_t b = readBuf[i];

            // JPEG SOI: FF D8
            if (!inFrame && i < read - 1 && readBuf[i] == 0xFF && readBuf[i + 1] == 0xD8) {
                inFrame = true;
                frameLen = 0;
            }

            if (inFrame) {
                if (frameLen < jpegBufSize - 1) {
                    jpegFrame[frameLen++] = b;
                }

                // JPEG EOI: FF D9
                if (frameLen > 1 && b == 0xD9 && jpegFrame[frameLen - 2] == 0xFF) {
                    inFrame = false;

                    // Decode this JPEG frame
                    if (jpeg.openRAM(jpegFrame, frameLen, jpegDrawCallback)) {
                        int jw = jpeg.getWidth();
                        int jh = jpeg.getHeight();

                        // Calculate scale to fit display
                        int scale = JPEG_SCALE_HALF;
                        int scaledW = jw / 2;
                        int scaledH = jh / 2;

                        if (scaledW > tft.width() || scaledH > tft.height()) {
                            scale = JPEG_SCALE_QUARTER;
                            scaledW = jw / 4;
                            scaledH = jh / 4;
                        }
                        if (scaledW > tft.width() || scaledH > tft.height()) {
                            scale = JPEG_SCALE_EIGHTH;
                            scaledW = jw / 8;
                            scaledH = jh / 8;
                        }

                        int xOff = max(0, (tft.width() - scaledW) / 2);
                        int yOff = max(0, (tft.height() - scaledH) / 2);

                        jpeg.decode(xOff, yOff, scale);
                        jpeg.close();

                        totalFrames++;

                        // Update progress bar every 30 frames
                        if (totalFrames % 30 == 0) {
                            uint32_t elapsed = millis() - playbackStartMs;
                            float fps = totalFrames * 1000.0f / elapsed;

                            // Progress bar at bottom
                            float progress = (float)mpegFile.position() / mpegFile.size();
                            drawProgressBar(10, tft.height() - 10, tft.width() - 20, 5, progress);

                            // FPS counter
                            tft.setTextColor(TFT_GREEN, TFT_BLACK);
                            tft.setCursor(10, tft.height() - 22);
                            tft.printf("FPS:%d F:%d  ", (int)fps, totalFrames);
                        }
                    }
                }
            }
        }
    }

    mpegFile.close();

    uint32_t elapsed = millis() - playbackStartMs;
    Serial.printf("Done: %d frames in %lu ms (%.1f FPS)\n",
                  totalFrames, elapsed, totalFrames * 1000.0f / elapsed);

    return true;
}

// ─── JPEG decode callback (called for each decoded JPEG) ──────────────────────
int jpegDrawCallback(JPEGDRAW* pDraw) {
    // Draw the decoded pixels to the TFT
    // draw16bitBeRGBBitmap expects big-endian RGB565
    tft.pushImage(pDraw->x, pDraw->y, pDraw->iWidth, pDraw->iHeight, pDraw->pPixels);
    return 1;
}

// ─── Helper: Format bytes ─────────────────────────────────────────────────────
String formatBytes(size_t bytes) {
    if (bytes < 1024) return String(bytes) + " B";
    else if (bytes < 1024 * 1024) return String(bytes / 1024.0, 2) + " KB";
    else return String(bytes / 1024.0 / 1024.0, 2) + " MB";
}