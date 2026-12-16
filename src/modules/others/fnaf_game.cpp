#include "fnaf_game.h"
#include "core/display.h"
#include "core/mykeyboard.h"
#include "core/sd_functions.h"
#include "modules/others/audio.h"
#include <SD.h>
#include <globals.h>

// Mau sac RGB565
#define C_BLACK     0x0000
#define C_WHITE     0xFFFF
#define C_RED       0xF800
#define C_DARKRED   0x7800
#define C_GREEN     0x07E0
#define C_DARKGREEN 0x03E0
#define C_BLUE      0x001F
#define C_DARKBLUE  0x000F
#define C_CYAN      0x07FF
#define C_YELLOW    0xFFE0
#define C_ORANGE    0xFD20
#define C_PURPLE    0x780F
#define C_BROWN     0x8200
#define C_DARKBROWN 0x4100
#define C_GRAY      0x3186
#define C_DARKGRAY  0x18E3
#define C_LIGHTGRAY 0x8410

enum FnafState {
    STATE_START,
    STATE_OFFICE,
    STATE_CAM,
    STATE_POWEROUT,
    STATE_JUMPSCARE,
    STATE_GAMEOVER,
    STATE_WIN
};

struct Animatronic {
    int loc;
    int moveTimer;
    int doorTimer;
};

struct FoxyAI {
    int stage;
    int moveTimer;
    bool running;
    int runTimer;
};

static FnafState gameState = STATE_START;
static int lookDir = 1; // 0: Trai, 1: Giua, 2: Phai
static bool leftDoorClosed = false;
static bool rightDoorClosed = false;
static bool leftLightOn = false;
static bool rightLightOn = false;

static int currentCam = 0;
static const char *camNames[5] = {
    "CAM 1A: SAN KHAU",
    "CAM 1B: PHONG AN",
    "CAM 2A: HANH LANG TRAI",
    "CAM 2B: HANH LANG PHAI",
    "CAM 1C: HANG HAI TAC"
};

static float power = 100.0f;
static int lastShownPower = -1;
static int lastShownHour = -1;
static int lastShownUsage = -1;

static int nightHour = 0;
static int timeTicks = 0;
static const int ticksPerHour = 750;
static int animTick = 0;
static bool needFullRedraw = true;

static Animatronic bonnie = {0, 0, 0};
static Animatronic chica = {0, 0, 0};
static Animatronic freddy = {0, 0, 0};
static FoxyAI foxy = {0, 0, false, 0};

static String jumpscareWho = "";
static int jumpscareTimer = 0;
static bool drawnJpgOnce = false;

static bool hasBonImg = false;
static bool hasChiImg = false;
static bool hasFreImg = false;
static bool hasFoxImg = false;

// ==================== HE THONG AM THANH DA LUONG (ASYNC) ====================
static void playSfxAsync(const char *sfxName, unsigned int fallbackFreq, unsigned long fallbackDur) {
    if (!bruceConfig.soundEnabled) return;

    String mp3Path = "/fnaf_sfx/" + String(sfxName) + ".mp3";
    String wavPath = "/fnaf_sfx/" + String(sfxName) + ".wav";

    if (SD.exists(mp3Path)) {
        stopAudioPlayback();
        playAudioFile(&SD, mp3Path, PLAYBACK_ASYNC);
        return;
    }
    if (SD.exists(wavPath)) {
        stopAudioPlayback();
        playAudioFile(&SD, wavPath, PLAYBACK_ASYNC);
        return;
    }

    if (fallbackFreq > 0) {
        _tone(fallbackFreq, fallbackDur, PLAYBACK_ASYNC);
    }
}

static void scanAssets() {
    hasBonImg = SD.exists("/fnaf_img/bonnie.jpg");
    hasChiImg = SD.exists("/fnaf_img/chica.jpg");
    hasFreImg = SD.exists("/fnaf_img/freddy.jpg");
    hasFoxImg = SD.exists("/fnaf_img/foxy.jpg");
}

static void resetNight() {
    gameState = STATE_OFFICE;
    lookDir = 1;
    leftDoorClosed = false;
    rightDoorClosed = false;
    leftLightOn = false;
    rightLightOn = false;
    currentCam = 0;
    power = 100.0f;
    lastShownPower = -1;
    lastShownHour = -1;
    lastShownUsage = -1;
    nightHour = 0;
    timeTicks = 0;
    animTick = 0;

    bonnie = {0, 0, 0};
    chica = {0, 0, 0};
    freddy = {0, 0, 0};
    foxy = {0, 0, false, 0};
    needFullRedraw = true;
}

static void drawAnimatronicHead(int cx, int cy, const String &who) {
    if (who == "BONNIE") {
        tft.fillRect(cx - 5, cy - 11, 3, 7, C_PURPLE);
        tft.fillRect(cx + 2, cy - 11, 3, 7, C_PURPLE);
        tft.fillRect(cx - 6, cy - 4, 12, 10, C_PURPLE);
        tft.fillRect(cx - 4, cy - 2, 2, 2, C_RED);
        tft.fillRect(cx + 2, cy - 2, 2, 2, C_RED);
        tft.fillRect(cx - 3, cy + 3, 6, 2, C_LIGHTGRAY);
    } else if (who == "CHICA") {
        tft.fillRect(cx - 2, cy - 7, 4, 3, C_YELLOW);
        tft.fillRect(cx - 6, cy - 4, 12, 10, C_YELLOW);
        tft.fillRect(cx - 4, cy - 2, 2, 2, C_PURPLE);
        tft.fillRect(cx + 2, cy - 2, 2, 2, C_PURPLE);
        tft.fillRect(cx - 3, cy + 1, 6, 3, C_ORANGE);
    } else if (who == "FREDDY") {
        tft.fillRect(cx - 7, cy - 6, 3, 3, C_BROWN);
        tft.fillRect(cx + 4, cy - 6, 3, 3, C_BROWN);
        tft.fillRect(cx - 3, cy - 8, 6, 4, C_BLACK);
        tft.fillRect(cx - 6, cy - 4, 12, 10, C_BROWN);
        tft.fillRect(cx - 4, cy - 2, 2, 2, C_CYAN);
        tft.fillRect(cx + 2, cy - 2, 2, 2, C_CYAN);
        tft.fillRect(cx - 3, cy + 2, 6, 3, C_ORANGE);
    } else if (who == "FOXY") {
        tft.fillRect(cx - 7, cy - 7, 3, 4, C_RED);
        tft.fillRect(cx + 4, cy - 7, 3, 4, C_RED);
        tft.fillRect(cx - 6, cy - 4, 12, 10, C_RED);
        tft.fillRect(cx - 4, cy - 2, 2, 2, C_YELLOW);
        tft.fillRect(cx + 2, cy - 2, 3, 2, C_BLACK);
        tft.fillRect(cx - 4, cy + 2, 8, 3, C_ORANGE);
    }
}

static void drawJumpscareHead(int cx, int cy, const String &who) {
    int openMouth = (animTick % 4 < 2) ? 4 : 0;

    if (who == "BONNIE") {
        tft.fillRect(cx - 16, cy - 38, 8, 18, C_PURPLE);
        tft.fillRect(cx + 8, cy - 38, 8, 18, C_PURPLE);
        tft.fillRect(cx - 20, cy - 20, 40, 26, C_PURPLE);
        tft.fillRect(cx - 14, cy - 14, 10, 8, C_BLACK);
        tft.fillRect(cx + 4, cy - 14, 10, 8, C_BLACK);
        tft.fillRect(cx - 11, cy - 12, 4, 4, C_RED);
        tft.fillRect(cx + 7, cy - 12, 4, 4, C_RED);
        tft.fillRect(cx - 15, cy + 6 + openMouth, 30, 12, C_PURPLE);
        tft.fillRect(cx - 12, cy + 5, 24, 5 + openMouth, C_BLACK);
    } else if (who == "CHICA") {
        tft.fillRect(cx - 20, cy - 20, 40, 32, C_YELLOW);
        tft.fillRect(cx - 14, cy - 14, 10, 9, C_WHITE);
        tft.fillRect(cx + 4, cy - 14, 10, 9, C_WHITE);
        tft.fillRect(cx - 11, cy - 11, 4, 4, C_PURPLE);
        tft.fillRect(cx + 7, cy - 11, 4, 4, C_PURPLE);
        tft.fillRect(cx - 12, cy - 3, 24, 8, C_ORANGE);
        tft.fillRect(cx - 10, cy + 5, 20, 5 + openMouth, C_BLACK);
    } else if (who == "FREDDY") {
        tft.fillRect(cx - 24, cy - 26, 10, 10, C_BROWN);
        tft.fillRect(cx + 14, cy - 26, 10, 10, C_BROWN);
        tft.fillRect(cx - 8, cy - 36, 16, 12, C_BLACK);
        tft.fillRect(cx - 20, cy - 20, 40, 30, C_BROWN);
        tft.fillRect(cx - 14, cy - 14, 10, 8, C_BLACK);
        tft.fillRect(cx + 4, cy - 14, 10, 8, C_BLACK);
        tft.fillRect(cx - 11, cy - 12, 4, 4, C_CYAN);
        tft.fillRect(cx + 7, cy - 12, 4, 4, C_CYAN);
        tft.fillRect(cx - 14, cy + 5, 28, 6 + openMouth, C_BLACK);
    } else {
        tft.fillRect(cx - 24, cy - 28, 10, 12, C_RED);
        tft.fillRect(cx + 14, cy - 28, 10, 12, C_RED);
        tft.fillRect(cx - 20, cy - 20, 40, 28, C_RED);
        tft.fillRect(cx - 14, cy - 14, 10, 8, C_BLACK);
        tft.fillRect(cx - 11, cy - 12, 4, 4, C_YELLOW);
        tft.fillRect(cx + 3, cy - 15, 12, 9, C_BLACK);
        tft.fillRect(cx - 14, cy + 4, 28, 6 + openMouth, C_BLACK);
    }
}

static void updateHUDPartial(bool force) {
    int pwrInt = max(0, (int)ceil(power));
    int usage = 1;
    if (gameState == STATE_CAM) usage++;
    if (leftDoorClosed) usage++;
    if (rightDoorClosed) usage++;
    if (leftLightOn || rightLightOn) usage++;

    tft.setTextSize(1);
    tft.setTextColor(C_WHITE, C_BLACK);

    if (force || pwrInt != lastShownPower) {
        tft.fillRect(0, 0, 62, 14, C_BLACK);
        tft.setCursor(4, 3);
        tft.printf("PIN:%d%%", pwrInt);
        lastShownPower = pwrInt;
    }

    if (force || usage != lastShownUsage) {
        tft.fillRect(62, 0, 40, 14, C_BLACK);
        for (int u = 0; u < usage; u++) {
            uint16_t uCol = (u < 2) ? C_GREEN : (u == 2 ? C_YELLOW : C_RED);
            tft.fillRect(64 + u * 5, 3, 3, 7, uCol);
        }
        lastShownUsage = usage;
    }

    if (force || nightHour != lastShownHour) {
        tft.fillRect(tftWidth - 48, 0, 48, 14, C_BLACK);
        tft.setCursor(tftWidth - 44, 3);
        tft.printf("%d GIO", nightHour == 0 ? 12 : nightHour);
        lastShownHour = nightHour;
    }
}

static void drawOffice() {
    int topY = 16;
    int roomH = tftHeight - 30;
    int midX = tftWidth / 2;
    int deskW = 56;
    int deskX = midX - deskW / 2;
    int deskY = topY + roomH - 18;

    if (needFullRedraw) {
        tft.fillScreen(C_BLACK);
        updateHUDPartial(true);

        tft.fillRect(4, topY, tftWidth - 8, roomH - 14, C_DARKGRAY);
        for (int fx = 4; fx < tftWidth - 10; fx += 8) {
            uint16_t tileCol = ((fx / 8) % 2 == 0) ? C_WHITE : C_BLACK;
            tft.fillRect(fx, topY + roomH - 14, 8, 7, tileCol);
            tft.fillRect(fx, topY + roomH - 7, 8, 7, tileCol == C_WHITE ? C_BLACK : C_WHITE);
        }

        // Poster
        tft.fillRect(midX - 22, topY + 4, 44, 24, C_LIGHTGRAY);
        tft.fillRect(midX - 20, topY + 6, 40, 20, C_DARKBLUE);
        tft.setTextSize(1);
        tft.setTextColor(C_WHITE, C_DARKBLUE);
        tft.setCursor(midX - 14, topY + 12);
        tft.print("PARTY");

        // Cua trai
        int ldX = 10, ldY = topY + 8, ldW = 38, ldH = roomH - 14;
        tft.fillRect(ldX - 3, ldY - 3, ldW + 6, ldH + 6, lookDir == 0 ? C_YELLOW : C_LIGHTGRAY);

        if (leftDoorClosed) {
            tft.fillRect(ldX, ldY, ldW, ldH, C_GRAY);
            for (int sy = ldY + 6; sy < ldY + ldH - 4; sy += 10)
                tft.fillRect(ldX + 2, sy, ldW - 4, 2, C_DARKGRAY);
            tft.setTextColor(C_WHITE, C_GRAY);
            tft.setCursor(ldX + 7, ldY + ldH / 2 - 4);
            tft.print("KHOA");
        } else if (leftLightOn) {
            tft.fillRect(ldX, ldY, ldW, ldH, C_WHITE);
            if (bonnie.loc == 5) drawAnimatronicHead(ldX + ldW / 2, ldY + ldH / 2, "BONNIE");
            else if (foxy.running) drawAnimatronicHead(ldX + ldW / 2, ldY + ldH / 2, "FOXY");
        } else {
            tft.fillRect(ldX, ldY, ldW, ldH, C_BLACK);
        }

        tft.fillRect(ldX + ldW + 2, ldY + 8, 7, 24, C_BLACK);
        tft.fillRect(ldX + ldW + 3, ldY + 10, 5, 8, leftLightOn ? C_YELLOW : C_GRAY);
        tft.fillRect(ldX + ldW + 3, ldY + 21, 5, 8, leftDoorClosed ? C_RED : C_GREEN);

        // Ban lam viec
        tft.fillRect(deskX, deskY, deskW, 18, C_BROWN);
        tft.fillRect(deskX, deskY, deskW, 3, C_DARKBROWN);
        tft.fillRect(deskX + 3, deskY - 10, 14, 10, C_GRAY);
        tft.fillRect(midX - 3, deskY - 9, 6, 9, C_BLACK);
        tft.fillRect(deskX + deskW - 11, deskY - 7, 6, 7, C_RED);

        // Cua phai
        int rdW = 38, rdH = roomH - 14, rdX = tftWidth - 10 - rdW, rdY = topY + 8;
        tft.fillRect(rdX - 3, rdY - 3, rdW + 6, rdH + 6, lookDir == 2 ? C_YELLOW : C_LIGHTGRAY);

        if (rightDoorClosed) {
            tft.fillRect(rdX, rdY, rdW, rdH, C_GRAY);
            for (int rsy = rdY + 6; rsy < rdY + rdH - 4; rsy += 10)
                tft.fillRect(rdX + 2, rsy, rdW - 4, 2, C_DARKGRAY);
            tft.setTextColor(C_WHITE, C_GRAY);
            tft.setCursor(rdX + 7, rdY + rdH / 2 - 4);
            tft.print("KHOA");
        } else if (rightLightOn) {
            tft.fillRect(rdX, rdY, rdW, rdH, C_WHITE);
            if (chica.loc == 6) drawAnimatronicHead(rdX + rdW / 2, rdY + rdH / 2, "CHICA");
            else if (freddy.loc == 6) drawAnimatronicHead(rdX + rdW / 2, rdY + rdH / 2, "FREDDY");
        } else {
            tft.fillRect(rdX, rdY, rdW, rdH, C_BLACK);
        }

        tft.fillRect(rdX - 9, rdY + 8, 7, 24, C_BLACK);
        tft.fillRect(rdX - 8, rdY + 10, 5, 8, rightLightOn ? C_YELLOW : C_GRAY);
        tft.fillRect(rdX - 8, rdY + 21, 5, 8, rightDoorClosed ? C_RED : C_GREEN);

        // Huong dan day man hinh
        tft.fillRect(0, tftHeight - 12, tftWidth, 12, C_BLACK);
        tft.setTextColor(C_WHITE, C_BLACK);
        tft.setCursor(lookDir == 1 ? 12 : 2, tftHeight - 10);
        if (lookDir == 0) tft.print("[CUA TRAI] LEN:Den XUONG:Cua");
        else if (lookDir == 2) tft.print("[CUA PHAI] LEN:Den XUONG:Cua");
        else tft.print("<-/->:Quay mat  OK:Mo CAM");

        needFullRedraw = false;
    }

    updateHUDPartial(false);
    tft.fillRect(deskX + 5, deskY - 8, 10, 6, (animTick % 24 < 12) ? C_DARKBLUE : C_DARKGREEN);
    tft.fillRect(midX - 6, deskY - 11, 12, 6, (animTick % 6 < 3) ? C_LIGHTGRAY : C_GRAY);
}

static void drawCameraView() {
    int vx = 8, vy = 16, vw = tftWidth - 16, vh = tftHeight - 32;

    if (needFullRedraw) {
        tft.fillScreen(C_BLACK);
        updateHUDPartial(true);
        tft.fillRect(vx, vy, vw, vh, C_DARKGRAY);

        for (int sl = vy + 16; sl < vy + vh - 4; sl += 8)
            tft.drawFastHLine(vx + 2, sl, vw - 4, C_BLACK);

        int roomMidX = vx + vw / 2;
        int roomMidY = vy + vh / 2 + 6;
        tft.setTextSize(1);
        tft.setTextColor(C_WHITE, C_DARKGRAY);

        if (currentCam == 0) {
            tft.fillRect(vx + 2, vy + 14, 16, vh - 26, C_DARKRED);
            tft.fillRect(vx + vw - 18, vy + 14, 16, vh - 26, C_DARKRED);
            tft.fillRect(vx + 10, vy + vh - 14, vw - 20, 10, C_BROWN);
            if (bonnie.loc == 0) drawAnimatronicHead(roomMidX - 28, roomMidY, "BONNIE");
            if (freddy.loc == 0) drawAnimatronicHead(roomMidX, roomMidY, "FREDDY");
            if (chica.loc == 0) drawAnimatronicHead(roomMidX + 28, roomMidY, "CHICA");
        } else if (currentCam == 1) {
            tft.fillRect(vx + 16, roomMidY + 6, vw - 32, 6, C_WHITE);
            if (bonnie.loc == 1) drawAnimatronicHead(roomMidX - 26, roomMidY - 5, "BONNIE");
            if (freddy.loc == 1) drawAnimatronicHead(roomMidX, roomMidY - 5, "FREDDY");
            if (chica.loc == 1) drawAnimatronicHead(roomMidX + 26, roomMidY - 5, "CHICA");
        } else if (currentCam == 2) {
            if (bonnie.loc == 2) drawAnimatronicHead(roomMidX, roomMidY, "BONNIE");
            else if (bonnie.loc == 5) {
                drawAnimatronicHead(roomMidX - 24, roomMidY, "BONNIE");
                tft.setCursor(roomMidX - 10, roomMidY - 4);
                tft.print("DANG O CUA TRAI!");
            }
            if (foxy.running) {
                tft.fillRect(roomMidX - 54, roomMidY + 10, 108, 12, C_DARKRED);
                tft.setTextColor(C_WHITE, C_DARKRED);
                tft.setCursor(roomMidX - 50, roomMidY + 12);
                tft.print("! FOXY O CUA TRAI !");
            }
        } else if (currentCam == 3) {
            if (chica.loc == 3) drawAnimatronicHead(roomMidX - 16, roomMidY, "CHICA");
            if (freddy.loc == 3) drawAnimatronicHead(roomMidX + 16, roomMidY, "FREDDY");
            if (chica.loc == 6 || freddy.loc == 6) {
                tft.setCursor(roomMidX - 52, roomMidY + 12);
                tft.print("CO QUAI O CUA PHAI!");
            }
        } else if (currentCam == 4) {
            tft.fillRect(vx + 12, vy + 16, 20, vh - 20, C_PURPLE);
            tft.fillRect(vx + vw - 32, vy + 16, 20, vh - 20, C_PURPLE);
            tft.setCursor(roomMidX - 40, roomMidY - 4);
            if (foxy.stage == 0) tft.print("REM DANG DONG");
            else if (foxy.stage == 1) {
                drawAnimatronicHead(roomMidX, roomMidY - 4, "FOXY");
                tft.setCursor(roomMidX - 40, roomMidY + 10);
                tft.print("DANG LO DAU RA");
            } else if (foxy.stage == 2) {
                drawAnimatronicHead(roomMidX, roomMidY - 4, "FOXY");
                tft.setCursor(roomMidX - 32, roomMidY + 10);
                tft.print("SAP LAO RA!");
            } else tft.print("DANG O CUA TRAI!");
        }

        tft.drawRect(vx, vy, vw, vh, C_GREEN);
        tft.drawRect(vx + 1, vy + 1, vw - 2, vh - 2, C_GREEN);
        tft.setTextColor(C_GREEN, C_DARKGRAY);
        tft.setCursor(vx + 6, vy + 6);
        tft.print(camNames[currentCam]);

        tft.fillRect(0, tftHeight - 12, tftWidth, 12, C_BLACK);
        tft.setTextColor(C_WHITE, C_BLACK);
        tft.setCursor(10, tftHeight - 10);
        tft.print("<-/->:Doi CAM   OK:Thoat");

        needFullRedraw = false;
    }

    updateHUDPartial(false);
    tft.fillRect(vx + vw - 14, vy + 6, 6, 6, (animTick % 28 < 14) ? C_RED : C_DARKGRAY);
}

static void triggerJumpscare(const String &who) {
    gameState = STATE_JUMPSCARE;
    jumpscareWho = who;
    jumpscareTimer = 0;
    drawnJpgOnce = false;
    playSfxAsync("jumpscare", 1800, 180);
}

static void updateAI() {
    float difficulty = 1.0f + nightHour * 0.25f;

    bonnie.moveTimer++;
    if (bonnie.moveTimer >= (int)(200 / difficulty)) {
        bonnie.moveTimer = 0;
        if (random(100) < 58) {
            if (bonnie.loc == 0) bonnie.loc = 1;
            else if (bonnie.loc == 1) bonnie.loc = 2;
            else if (bonnie.loc == 2) {
                bonnie.loc = 5;
                bonnie.doorTimer = 0;
                playSfxAsync("footstep", 140, 60);
            }
            if (gameState == STATE_CAM || (gameState == STATE_OFFICE && leftLightOn)) needFullRedraw = true;
        }
    }
    if (bonnie.loc == 5) {
        bonnie.doorTimer++;
        if (bonnie.doorTimer > 180) {
            if (leftDoorClosed) {
                bonnie.loc = 1;
                bonnie.doorTimer = 0;
                _tone(220, 45, PLAYBACK_ASYNC);
                if (gameState == STATE_CAM || (gameState == STATE_OFFICE && leftLightOn)) needFullRedraw = true;
            } else {
                triggerJumpscare("BONNIE");
                return;
            }
        }
    }

    chica.moveTimer++;
    if (chica.moveTimer >= (int)(215 / difficulty)) {
        chica.moveTimer = 0;
        if (random(100) < 55) {
            if (chica.loc == 0) chica.loc = 1;
            else if (chica.loc == 1) chica.loc = 3;
            else if (chica.loc == 3) {
                chica.loc = 6;
                chica.doorTimer = 0;
                playSfxAsync("footstep", 140, 60);
            }
            if (gameState == STATE_CAM || (gameState == STATE_OFFICE && rightLightOn)) needFullRedraw = true;
        }
    }
    if (chica.loc == 6) {
        chica.doorTimer++;
        if (chica.doorTimer > 180) {
            if (rightDoorClosed) {
                chica.loc = 1;
                chica.doorTimer = 0;
                _tone(220, 45, PLAYBACK_ASYNC);
                if (gameState == STATE_CAM || (gameState == STATE_OFFICE && rightLightOn)) needFullRedraw = true;
            } else {
                triggerJumpscare("CHICA");
                return;
            }
        }
    }

    if (nightHour >= 2) {
        freddy.moveTimer++;
        if (freddy.moveTimer >= (int)(240 / difficulty)) {
            freddy.moveTimer = 0;
            if (gameState != STATE_CAM && random(100) < 50) {
                if (freddy.loc == 0) freddy.loc = 1;
                else if (freddy.loc == 1) freddy.loc = 3;
                else if (freddy.loc == 3) {
                    freddy.loc = 6;
                    freddy.doorTimer = 0;
                    playSfxAsync("freddy_laugh", 110, 80);
                }
                if (gameState == STATE_OFFICE && rightLightOn) needFullRedraw = true;
            }
        }
        if (freddy.loc == 6) {
            freddy.doorTimer++;
            if (freddy.doorTimer > 155) {
                if (rightDoorClosed) {
                    freddy.loc = 3;
                    freddy.doorTimer = 0;
                    _tone(220, 45, PLAYBACK_ASYNC);
                    if (gameState == STATE_OFFICE && rightLightOn) needFullRedraw = true;
                } else {
                    triggerJumpscare("FREDDY");
                    return;
                }
            }
        }
    }

    if (!foxy.running) {
        if (!(gameState == STATE_CAM && currentCam == 4)) {
            foxy.moveTimer++;
            if (foxy.moveTimer >= (int)(260 / difficulty)) {
                foxy.moveTimer = 0;
                foxy.stage++;
                if (foxy.stage >= 3) {
                    foxy.running = true;
                    foxy.runTimer = 0;
                    playSfxAsync("foxy_run", 650, 70);
                }
                if (gameState == STATE_CAM && (currentCam == 4 || currentCam == 2)) needFullRedraw = true;
            }
        }
    } else {
        foxy.runTimer++;
        if (foxy.runTimer > 140) {
            if (leftDoorClosed) {
                power = max(0.0f, power - 3.0f);
                foxy.running = false;
                foxy.stage = 0;
                foxy.runTimer = 0;
                playSfxAsync("foxy_knock", 120, 120);
                if (gameState == STATE_CAM || (gameState == STATE_OFFICE && leftLightOn)) needFullRedraw = true;
            } else {
                triggerJumpscare("FOXY");
                return;
            }
        }
    }
}

static void showStartScreen() {
    tft.fillScreen(C_BLACK);
    tft.setTextSize(1);
    tft.setTextColor(C_WHITE, C_BLACK);
    tft.setCursor(16, 14);
    tft.print("5 DEM KINH HOANG (C++ ASYNC)");
    drawAnimatronicHead(tftWidth / 2, 40, "FREDDY");
    tft.setCursor(8, 60);
    tft.print("<-/-> : Quay mat / Doi CAM");
    tft.setCursor(8, 72);
    tft.print("OK    : Mo / Tat Camera");
    tft.setCursor(8, 84);
    tft.print("LEN/XUONG : Bat Den / Cua");
    int imgCount = (hasBonImg ? 1 : 0) + (hasChiImg ? 1 : 0) + (hasFreImg ? 1 : 0) + (hasFoxImg ? 1 : 0);
    tft.setCursor(8, 96);
    tft.printf("Anh SD: %d/4 | Dual-Core Audio", imgCount);
    tft.setCursor(12, 114);
    tft.print("An OK de bat dau truc dem");
}

static void showWinScreen() {
    tft.fillScreen(C_BLACK);
    tft.setTextSize(2);
    tft.setTextColor(C_YELLOW, C_BLACK);
    tft.setCursor(tftWidth / 2 - 52, 42);
    tft.print("6:00 SANG");
    tft.setTextSize(1);
    tft.setTextColor(C_WHITE, C_BLACK);
    tft.setCursor(tftWidth / 2 - 70, 72);
    tft.print("BAN DA SONG SOT QUA DEM!");
    tft.setCursor(tftWidth / 2 - 50, 96);
    tft.print("An OK de choi lai");
}

void fnaf_setup() {
    scanAssets();
    gameState = STATE_START;
    showStartScreen();
    fnaf_loop();
}

void fnaf_loop() {
    while (true) {
        if (check(EscPress)) {
            stopAudioPlayback();
            returnToMenu = true;
            break;
        }

        animTick++;

        if (gameState == STATE_START) {
            if (check(SelPress)) {
                playSfxAsync("start", 1000, 40);
                resetNight();
            }
        } else if (gameState == STATE_OFFICE || gameState == STATE_CAM) {
            timeTicks++;
            if (timeTicks >= ticksPerHour) {
                timeTicks = 0;
                nightHour++;
                playSfxAsync("hour", 750, 50);
                if (nightHour >= 6) {
                    gameState = STATE_WIN;
                    showWinScreen();
                    playSfxAsync("win", 1046, 300);
                    continue;
                }
            }

            float drain = 0.0032f;
            if (gameState == STATE_CAM) drain += 0.0085f;
            if (leftDoorClosed) drain += 0.0095f;
            if (rightDoorClosed) drain += 0.0095f;
            if (leftLightOn) drain += 0.0075f;
            if (rightLightOn) drain += 0.0075f;

            power -= drain;
            if (power <= 0.0f) {
                power = 0.0f;
                leftDoorClosed = false;
                rightDoorClosed = false;
                leftLightOn = false;
                rightLightOn = false;
                gameState = STATE_POWEROUT;
                jumpscareTimer = 0;
                tft.fillScreen(C_BLACK);
                tft.setTextSize(1);
                tft.setTextColor(C_WHITE, C_BLACK);
                tft.setCursor(tftWidth / 2 - 42, tftHeight / 2);
                tft.print("MAT DIEN ROI...");
                playSfxAsync("powerout", 180, 300);
                continue;
            }

            if (gameState == STATE_OFFICE) {
                if (check(PrevPress)) {
                    if (lookDir > 0) {
                        lookDir--;
                        playSfxAsync("turn", 700, 20);
                        leftLightOn = false;
                        rightLightOn = false;
                        needFullRedraw = true;
                    }
                }
                if (check(NextPress)) {
                    if (lookDir < 2) {
                        lookDir++;
                        playSfxAsync("turn", 700, 20);
                        leftLightOn = false;
                        rightLightOn = false;
                        needFullRedraw = true;
                    }
                }
                if (check(UpPress)) {
                    if (lookDir == 0) {
                        leftLightOn = !leftLightOn;
                        rightLightOn = false;
                        if (leftLightOn && (bonnie.loc == 5 || foxy.running)) {
                            playSfxAsync("scare", 420, 90);
                        } else {
                            playSfxAsync(leftLightOn ? "light_on" : "light_off", leftLightOn ? 1150 : 600, 30);
                        }
                        needFullRedraw = true;
                    } else if (lookDir == 2) {
                        rightLightOn = !rightLightOn;
                        leftLightOn = false;
                        if (rightLightOn && (chica.loc == 6 || freddy.loc == 6)) {
                            playSfxAsync("scare", 420, 90);
                        } else {
                            playSfxAsync(rightLightOn ? "light_on" : "light_off", rightLightOn ? 1150 : 600, 30);
                        }
                        needFullRedraw = true;
                    }
                }
                if (check(DownPress)) {
                    if (lookDir == 0) {
                        leftDoorClosed = !leftDoorClosed;
                        playSfxAsync(leftDoorClosed ? "door_close" : "door_open", leftDoorClosed ? 190 : 320, 65);
                        needFullRedraw = true;
                    } else if (lookDir == 2) {
                        rightDoorClosed = !rightDoorClosed;
                        playSfxAsync(rightDoorClosed ? "door_close" : "door_open", rightDoorClosed ? 190 : 320, 65);
                        needFullRedraw = true;
                    }
                }
                if (check(SelPress)) {
                    leftLightOn = false;
                    rightLightOn = false;
                    gameState = STATE_CAM;
                    playSfxAsync("cam_open", 1300, 35);
                    needFullRedraw = true;
                }
            } else if (gameState == STATE_CAM) {
                if (check(PrevPress)) {
                    currentCam = (currentCam + 4) % 5;
                    playSfxAsync("cam_switch", 1050, 25);
                    needFullRedraw = true;
                }
                if (check(NextPress)) {
                    currentCam = (currentCam + 1) % 5;
                    playSfxAsync("cam_switch", 1050, 25);
                    needFullRedraw = true;
                }
                if (check(SelPress)) {
                    gameState = STATE_OFFICE;
                    playSfxAsync("cam_close", 850, 35);
                    needFullRedraw = true;
                }
            }

            updateAI();

            if (gameState == STATE_OFFICE) drawOffice();
            else if (gameState == STATE_CAM) drawCameraView();

        } else if (gameState == STATE_POWEROUT) {
            jumpscareTimer++;
            if (jumpscareTimer == 55) {
                drawAnimatronicHead(tftWidth / 2, tftHeight / 2 - 8, "FREDDY");
                playSfxAsync("music_box", 392, 180);
            }
            if (jumpscareTimer > 160) {
                triggerJumpscare("FREDDY");
            }
        } else if (gameState == STATE_JUMPSCARE) {
            jumpscareTimer++;
            if (!drawnJpgOnce) {
                tft.fillScreen(C_BLACK);
                String imgPath = "/fnaf_img/" + jumpscareWho + ".jpg";
                imgPath.toLowerCase();
                if (SD.exists(imgPath)) {
                    tft.drawJpgFile(SD, imgPath.c_str(), 0, 0);
                } else {
                    drawJumpscareHead(tftWidth / 2, tftHeight / 2, jumpscareWho);
                }
                drawnJpgOnce = true;
            }
            uint16_t bCol = (jumpscareTimer % 2 == 0) ? C_RED : C_BLACK;
            tft.drawRect(0, 0, tftWidth, tftHeight, bCol);
            tft.drawRect(1, 1, tftWidth - 2, tftHeight - 2, bCol);

            if (jumpscareTimer > 55) {
                tft.fillScreen(C_BLACK);
                tft.setTextSize(2);
                tft.setTextColor(C_RED, C_BLACK);
                tft.setCursor(tftWidth / 2 - 52, 42);
                tft.print("THUA CUOC");
                tft.setTextSize(1);
                tft.setTextColor(C_WHITE, C_BLACK);
                tft.setCursor(tftWidth / 2 - 54, 68);
                tft.printf("Bi %s tom gon!", jumpscareWho.c_str());
                tft.setCursor(tftWidth / 2 - 50, 92);
                tft.print("An OK de choi lai");
                gameState = STATE_GAMEOVER;
            }
        } else if (gameState == STATE_GAMEOVER || gameState == STATE_WIN) {
            if (check(SelPress)) {
                playSfxAsync("start", 1000, 40);
                resetNight();
            }
        }

        vTaskDelay(pdMS_TO_TICKS(16));
    }
    delay(150);
}
