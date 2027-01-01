#include "nextbot_game.h"
#include "core/display.h"
#include "core/mykeyboard.h"
#include "modules/others/audio.h"
#include <SD.h>
#include <globals.h>
#include <math.h>

#define NB_BLACK 0x0000
#define NB_WHITE 0xFFFF
#define NB_RED 0xF800
#define NB_DARKRED 0x5800
#define NB_GREEN 0x07E0
#define NB_BLUE 0x0295
#define NB_CYAN 0x07FF
#define NB_YELLOW 0xFFE0
#define NB_ORANGE 0xFD20
#define NB_WOOD 0xA340
#define NB_BROWN 0x8200
#define NB_GRAY 0x6B4D
#define NB_DARKGRAY 0x2104
#define NB_CREAM 0xDF19
#define NB_OLDPOSTER 0xCE52
#define MAP_SIZE 64
#define MAX_BOTS 4
#define MAX_PLAYERS 3

// 0:Trong, 1:Tuong, 2:Xe/Ke, 3:Cot, 4:SafeZone, 6:CuaDong, 7:CuaMo, 8:HopDienHong, 9:HopDienSua, 10:DocTang, 12:CuaTuDong, 13:ShopTienLoi, 14:ShopThoiTrang, 15:KhuAmThuc, 16:PosterCu, 17:GheBang, 18:MayBanNuoc
static uint8_t worldMap[3][MAP_SIZE][MAP_SIZE];
static uint16_t botTex[MAX_BOTS][32 * 32];
static bool botTexLoaded[MAX_BOTS] = {false, false, false, false};

struct Nextbot { float x, y; int type; float speed; int floor; };
struct BotPlayer { float x, y; int floor; uint16_t shirtCol; unsigned long respawnTime; bool alive; };
static BotPlayer allies[MAX_PLAYERS];
enum NbState { NB_START, NB_SETTINGS, NB_PLAY, NB_JUMPSCARE, NB_OVER };
static TFT_eSPI nbHost = TFT_eSPI();
static TFT_eSprite spr = TFT_eSprite(&nbHost);
static bool sprReady = false, inSafeZone = false, flashlightOn = false, blackout = false, jumpscareEnabled = true;
static NbState nbState = NB_START;
static int currentFloor = 0, fixedBoxes = 0, menuIdx = 0, setIdx = 0, killerType = 0;
static unsigned long jumpscareStart = 0, lastBlackoutRoll = 0;
static float posX = 2.5f, posY = 2.5f, dirX = 1.0f, dirY = 0.0f, planeX = 0.0f, planeY = 0.66f, jumpZ = 0.0f, jumpVel = 0.0f, playerZ = 0.0f;
static int bhopCombo = 0, surviveSec = 0, escHoldProg = 0, repairProg = 0, lookObj = 0, lookMX = -1, lookMY = -1;
static unsigned long landTime = 0, startTime = 0, nextBlackoutTime = 0;
static Nextbot bots[MAX_BOTS];
static float zBuffer[320];
static uint32_t rngState = 0x12345678;
static inline uint32_t fastRand() {
    uint32_t x = rngState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return rngState = x;
}

static bool nbLeft()  { return check(PrevPress) || (digitalRead(39) == LOW); }
static bool nbRight() { return check(NextPress) || (digitalRead(38) == LOW); }
static bool nbUp()    { return check(UpPress)   || (digitalRead(41) == LOW); }
static bool nbDown()  { return check(DownPress) || (digitalRead(40) == LOW); }
static bool nbOk()    {
    if (SelPress) return true;
    #if defined(SEL_BTN)
    if (SEL_BTN >= 0 && digitalRead(SEL_BTN) == LOW) return true;
    #endif
    return (digitalRead(0) == LOW);
}
static bool nbEsc()   {
    #if defined(ESC_BTN)
    if (ESC_BTN > 0 && digitalRead(ESC_BTN) == LOW) return true;
    #endif
    return check(EscPress);
}

static void nbSfx(const char* name, unsigned int freq, unsigned long dur) {
    if (!bruceConfig.soundEnabled) return;
    String p = "/nextbot_sfx/" + String(name) + ".mp3";
    if (SD.exists(p)) { stopAudioPlayback(); playAudioFile(&SD, p, PLAYBACK_ASYNC); return; }
    if (freq > 0) _tone(freq, dur, PLAYBACK_ASYNC);
}

static void loadBotImagesFromSD() {
    for (int i = 0; i < MAX_BOTS; i++) {
        String path = "/nextbot_img/bot" + String(i) + ".bin";
        if (SD.exists(path)) {
            File f = SD.open(path, FILE_READ);
            if (f && f.size() >= 2048) { f.read((uint8_t*)botTex[i], 2048); botTexLoaded[i] = true; }
            if (f) f.close();
        }
    }
}


static void buildDualFloorMap() {
    memset(worldMap, 0, sizeof(worldMap));
    for (int f = 0; f < 2; f++) {
        for (int i = 0; i < MAP_SIZE; i++) {
            worldMap[f][0][i] = worldMap[f][MAP_SIZE - 1][i] = (i % 7 == 3) ? 16 : 1;
            worldMap[f][i][0] = worldMap[f][i][MAP_SIZE - 1] = (i % 7 == 4) ? 16 : 1;
        }
    }
    // TANG 1: Cot be tong, dan xe o to day dac, coc tieu & thung hang kho
    for (int r = 6; r < MAP_SIZE - 6; r += 6) for (int c = 6; c < MAP_SIZE - 6; c += 6) worldMap[0][r][c] = 3;
    for (int r = 6; r < MAP_SIZE - 8; r += 6) {
        for (int c = 8; c < MAP_SIZE - 9; c += 6) {
            if ((r + c) % 12 == 0) { worldMap[0][r][c] = 19; continue; } // Coc tieu chan cho
            worldMap[0][r][c] = 2; worldMap[0][r][c + 1] = 2; // Than xe o to 2 o
        }
    }
    for (int r = 10; r < 50; r += 10) {
        worldMap[0][r][2] = 18; worldMap[0][r + 2][2] = 17;
        worldMap[0][r][MAP_SIZE - 3] = 20; worldMap[0][r + 1][MAP_SIZE - 3] = 21; // Thung hang & Xe nang
    }
    for (int c = 10; c < 52; c += 8) { worldMap[0][28][c] = 19; worldMap[0][34][c] = 19; } // Hang coc tieu giua bai

    // TANG 2: Tuong ngan shop & cua truot tu dong
    for (int r = 10; r < MAP_SIZE - 10; r++) {
        worldMap[1][r][20] = (r % 6 == 2) ? 16 : 1;
        worldMap[1][r][43] = (r % 6 == 4) ? 16 : 1;
    }
    for (int c = 1; c < MAP_SIZE - 1; c++) { if (c < 20 || c > 43) { worldMap[1][24][c] = 1; worldMap[1][42][c] = 1; } }
    worldMap[1][16][20] = worldMap[1][17][20] = 12; worldMap[1][32][20] = worldMap[1][33][20] = 12; worldMap[1][50][20] = worldMap[1][51][20] = 12;
    worldMap[1][16][43] = worldMap[1][17][43] = 12; worldMap[1][32][43] = worldMap[1][33][43] = 12; worldMap[1][50][43] = worldMap[1][51][43] = 12;

    // Noi that ben trong 3 khu shop Tang 2
    for (int r = 12; r < 22; r += 4) { worldMap[1][r][8] = worldMap[1][r][9] = 13; worldMap[1][r][54] = worldMap[1][r][55] = 13; }
    for (int r = 26; r < 38; r += 4) { worldMap[1][r][8] = worldMap[1][r][9] = 14; worldMap[1][r][54] = worldMap[1][r][55] = 14; }
    for (int r = 44; r < 54; r += 4) { worldMap[1][r][8] = worldMap[1][r][9] = 15; worldMap[1][r][54] = worldMap[1][r][55] = 15; worldMap[1][r][14] = 25; worldMap[1][r][49] = 25; }

    // Trang tri day dac sanh chinh Tang 2 (Cot, Ghe bang, Chau cay, Thung rac, Ki-ot)
    for (int r = 12; r < MAP_SIZE - 12; r += 6) {
        worldMap[1][r][25] = worldMap[1][r][38] = 3;
        worldMap[1][r][27] = 22; worldMap[1][r][36] = 22; // Chau cay xanh
        worldMap[1][r + 2][31] = 17; worldMap[1][r + 2][32] = 17; // Ghe bang doi
        worldMap[1][r + 2][29] = 23; // Thung rac
        if (r % 12 == 0) { worldMap[1][r + 4][31] = 24; worldMap[1][r + 4][32] = 18; } // Bien quang cao + May ban nuoc
    }

    // Con doc noi tang
    for (int r = 52; r <= 57; r++) {
        for (int c = 30; c <= 33; c++) { worldMap[0][r][c] = 10; worldMap[1][r][c] = 10; }
        worldMap[0][r][29] = worldMap[0][r][34] = 3; worldMap[1][r][29] = worldMap[1][r][34] = 3;
    }

    // 2 Phong Safe Zone & 3 Hop cau dao dien
    for (int r = 1; r < 5; r++) for (int c = 1; c < 5; c++) worldMap[0][r][c] = (r == 4 || c == 4) ? 1 : 4;
    worldMap[0][4][2] = 6;
    for (int r = 1; r < 5; r++) for (int c = MAP_SIZE - 5; c < MAP_SIZE - 1; c++) worldMap[1][r][c] = (r == 4 || c == MAP_SIZE - 5) ? 1 : 4;
    worldMap[1][4][MAP_SIZE - 3] = 6;
    worldMap[0][12][18] = 8; worldMap[0][36][12] = 8; worldMap[1][20][31] = 8;
        // TANG BI MAT (currentFloor == 2): THE BACKROOMS LEVEL 0
    for (int r = 0; r < MAP_SIZE; r++) {
        for (int c = 0; c < MAP_SIZE; c++) {
            if (r == 0 || r == MAP_SIZE - 1 || c == 0 || c == MAP_SIZE - 1) worldMap[2][r][c] = 26;
            else if ((r % 6 == 0 && c % 4 != 0) || (c % 6 == 0 && r % 4 != 0)) worldMap[2][r][c] = 26;
            else if (r % 8 == 3 && c % 8 == 3) worldMap[2][r][c] = 27; // Cot vuong giay dan tuong vang
        }
    }
    // Don sach khu vuc dap xuong & dat cong thoat (28) o goc xa Backrooms
    for (int r = 2; r < 6; r++) for (int c = 2; c < 6; c++) worldMap[2][r][c] = 0;
    worldMap[2][MAP_SIZE - 4][MAP_SIZE - 4] = 28; // Cong thoat Backrooms ve Tang 1

    // Cong Noclip bi mat (28) giau o goc khuat Tang 1 (hang 3, cot 60)
    worldMap[0][3][MAP_SIZE - 4] = 28;

}



static uint16_t shadeCol(uint16_t col, float d, bool dark, float normX, float normY) {
    float f = 0.0f;
    if (!blackout) {
        f = 1.0f / (1.0f + d * d * 0.032f);
        if (flashlightOn && (normX * normX + normY * normY < 0.25f)) f *= 1.25f;
    } else {
        float rSq = normX * normX + normY * normY;
        if (flashlightOn && rSq < 0.34f) {
            float circleFalloff = 1.0f - (rSq / 0.34f);
            f = (1.35f / (1.0f + d * d * 0.055f)) * circleFalloff;
        } else { f = 0.08f; }
    }
    if (dark) f *= 0.78f;
    f = constrain(f, blackout ? 0.06f : 0.16f, 1.0f);
    uint8_t r = max(1, (int)(((col >> 11) & 0x1F) * f));
    uint8_t g = max(2, (int)(((col >> 5) & 0x3F) * f));
    uint8_t b = max(1, (int)((col & 0x1F) * f));
    return (r << 11) | (g << 5) | b;
}

static void drawBot(int t, int x0, int y0, int w, int h, float dist, float scX) {
    if (w < 3 || h < 3) return;
    int sX = max(0, x0), eX = min((int)tftWidth, x0 + w);
    int sY = max(0, y0), eY = min((int)tftHeight - 12, y0 + h);
    float normX = (2.0f * scX / (float)tftWidth) - 1.0f;

    if (botTexLoaded[t]) {
        for (int px = sX; px < eX; px++) {
            if (dist >= zBuffer[px]) continue;
            float colNormX = (2.0f * px / (float)tftWidth) - 1.0f;
            int tx = ((px - x0) * 32) / w;
            for (int py = sY; py < eY; py++) {
                int ty = ((py - y0) * 32) / h;
                uint16_t col = botTex[t][ty * 32 + tx]; col = (col >> 8) | (col << 8);
                bool isTransparent = (col == 0x0000) || (((col >> 11) & 0x1F) >= 28 && ((col >> 5) & 0x3F) >= 56 && (col & 0x1F) >= 28);
                if (!isTransparent) spr.drawPixel(px, py, shadeCol(col, dist, false, colNormX, 0.0f));
            }
        }
        return;
    }
    int midX = constrain(x0 + w / 2, 0, tftWidth - 1);
    if (dist >= zBuffer[midX] || eY <= sY) return;
    uint16_t bg = (t == 0) ? 0x18E3 : (t == 1) ? NB_DARKRED : (t == 2) ? NB_BLUE : NB_WHITE;
    spr.fillRect(sX, sY, eX - sX, eY - sY, shadeCol(bg, dist, false, normX, 0.0f));
    }
static void drawChaseStatic(float dist, int vH) {
    if (inSafeZone || dist >= 8.5f) return;

    float intensity = constrain((8.5f - dist) / 7.8f, 0.0f, 1.0f);
    int specks = (int)(intensity * intensity * 240.0f) + 12;

    for (int i = 0; i < specks; i++) {
        uint32_t r = fastRand();
        int nx = r % (tftWidth - 4);
        int ny = (r >> 9) % vH;
        int len = 1 + ((r >> 18) & 0x03);
        uint8_t tone = (r >> 21) & 0x03;
        uint16_t col = (tone == 0) ? NB_WHITE : (tone == 1) ? 0xAD55 : (tone == 2) ? NB_GRAY : NB_BLACK;
        spr.drawFastHLine(nx, ny, len, col);
    }

    if (dist < 4.2f) {
        int bars = (dist < 2.2f) ? 3 : 1;
        for (int b = 0; b < bars; b++) {
            uint32_t r = fastRand();
            int by = r % (vH - 2);
            int bx = (r >> 8) % (tftWidth / 2);
            int bw = 20 + ((r >> 16) % (tftWidth / 2));
            if (bx + bw > tftWidth) bw = tftWidth - bx;
            spr.drawFastHLine(bx, by, bw, (r & 1) ? NB_WHITE : NB_DARKGRAY);
            if (dist < 2.4f) spr.drawFastHLine(max(0, bx - 6), min(vH - 1, by + 1), bw, NB_RED);
        }
    }

    if (dist < 2.3f && ((millis() / 75) % 2 == 0)) {
        spr.drawRect(0, 0, tftWidth, vH, NB_RED);
        spr.drawRect(1, 1, tftWidth - 2, vH - 2, NB_DARKRED);
    }
}
static void drawAlly(int idx, int scX, int sH, float dist, int pOff, int vH) {
    if (sH < 4) return;
    int w = max(3, sH / 2);
    int x0 = scX - w / 2;
    int y0 = vH / 2 - sH / 2 + pOff;
    int midX = constrain(scX, 0, tftWidth - 1);
    if (dist >= zBuffer[midX]) return;

    int sX = max(0, x0), eX = min((int)tftWidth, x0 + w);
    int sY = max(0, y0), eY = min(vH, y0 + sH);
    if (eX <= sX || eY <= sY) return;

    float normX = (2.0f * scX / (float)tftWidth) - 1.0f;
    int headH = max(2, sH / 4);
    int bodyH = max(2, (sH * 2) / 5);

    // Dau (mau da)
    spr.fillRect(sX, sY, eX - sX, min(headH, eY - sY), shadeCol(0xFD55, dist, false, normX, 0.0f));
    // Than ao (mau rieng tung nguoi)
    int by = sY + headH;
    if (by < eY) spr.fillRect(sX, by, eX - sX, min(bodyH, eY - by), shadeCol(allies[idx].shirtCol, dist, false, normX, 0.0f));
    // Quan (xam dam)
    int ly = by + bodyH;
    if (ly < eY) spr.fillRect(sX, ly, eX - sX, eY - ly, shadeCol(0x2104, dist, false, normX, 0.0f));
    // Vong sang den pin khi mat dien
    if (blackout && sH > 8) spr.fillCircle(scX, by + bodyH / 2, max(2, sH / 6), NB_YELLOW);
}

    static void resetNb() {
    fixedBoxes = 0; blackout = false; flashlightOn = false; repairProg = 0;
    buildDualFloorMap();
    nbState = NB_PLAY;

    int spawnRoom = random(2);
    if (spawnRoom == 0) {
        currentFloor = 0; playerZ = 0.0f; posX = 2.5f; posY = 2.5f;
    } else {
        currentFloor = 1; playerZ = 1.0f; posX = 2.5f; posY = MAP_SIZE - 3.5f;
    }
    dirX = 1.0f; dirY = 0.0f; planeX = 0.0f; planeY = 0.66f;
    jumpZ = 0; jumpVel = 0; bhopCombo = 0; startTime = millis(); nextBlackoutTime = startTime + 40000; surviveSec = 0;

    bots[0] = {58.5f, 58.5f, 0, 0.085f, 0}; bots[1] = {58.5f, 8.5f, 1, 0.092f, 0};
    bots[2] = {8.5f, 58.5f, 2, 0.108f, 1};  bots[3] = {32.5f, 32.5f, 3, 0.088f, 1};
    allies[0] = {10.5f, 10.5f, 0, NB_RED, 0, true};
    allies[1] = {31.5f, 18.5f, 1, NB_GREEN, 0, true};
    allies[2] = {31.5f, 45.5f, 1, NB_YELLOW, 0, true};
        
  }


static void render3D() {
    int vH = tftHeight - 12;
    float minD = 99.0f;
    for (int i = 0; i < MAX_BOTS; i++) {
        if (bots[i].floor == currentFloor) {
            float d = sqrtf((posX - bots[i].x) * (posX - bots[i].x) + (posY - bots[i].y) * (posY - bots[i].y));
            if (d < minD) minD = d;
        }
    }
    int shakeY = (!inSafeZone && minD < 3.2f) ? ((int)(fastRand() % 5) - 2) : 0;
    int pOff = (int)((jumpZ + (playerZ - currentFloor) * 0.6f) * 28.0f) + shakeY;
    int hor = constrain(vH / 2 + pOff, 0, vH);

    if (blackout) {
        spr.fillRect(0, 0, tftWidth, hor, 0x0841);
        spr.fillRect(0, hor, tftWidth, vH - hor, 0x0841);
        if (flashlightOn) {
            spr.fillCircle(tftWidth / 2, vH / 2, vH / 2 - 4, 0x18E3);
            spr.fillCircle(tftWidth / 2, vH / 2, vH / 3, 0x2945);
        }
    } else if (currentFloor == 0) {

        // TANG 1: Tran xam nham (0x2945) + Den huynh quang trang, San nhua duong toi sam (0x1082)
        spr.fillRect(0, 0, tftWidth, hor, 0x2945);
        spr.fillRect(0, hor, tftWidth, vH - hor, 0x1082);
        if (hor > 18) {
            spr.fillRect(tftWidth / 2 - 46, hor / 4, 92, 3, NB_WHITE);
            spr.fillRect(tftWidth / 2 - 28, (hor * 2) / 3, 56, 2, 0xCE79);
        }
    } else if (currentFloor == 1) {
        // TANG 2: Tran thach cao xam xanh (0x31A6) khac han san lat gach caro (0x7BEF / 0x5AEB)
        spr.fillRect(0, 0, tftWidth, hor, 0x31A6);
        if (hor > 16) spr.fillRect(tftWidth / 2 - 20, hor / 3, 40, 2, NB_CREAM);
        for (int y = hor; y < vH; y += 3) {
            int rowD = (y - hor) / 6;
            uint16_t tileCol = ((rowD + (int)(posX + posY)) & 1) ? 0x7BEF : 0x5AEB;
            spr.fillRect(0, y, tftWidth, min(3, vH - y), tileCol);
        }
    
    } else if (currentFloor == 2) {
        // THE BACKROOMS: Tran tha o luoi vang nhat (0x9C60) + Den tuyp day dac, Tham am vang nau (0x7360)
        spr.fillRect(0, 0, tftWidth, hor, 0x9C60);
        spr.fillRect(0, hor, tftWidth, vH - hor, 0x7360);
        if (hor > 14) {
            for (int lx = 16; lx < tftWidth - 16; lx += 44) {
                spr.fillRect(lx, hor / 4, 24, 3, NB_WHITE);
                spr.fillRect(lx + 4, (hor * 2) / 3, 16, 2, NB_CREAM);
            }
        }
        }


    lookObj = 0; lookMX = -1; lookMY = -1;
    for (int x = 0; x < tftWidth; x += 2) {
        float camX = 2.0f * x / (float)tftWidth - 1.0f, rDX = dirX + planeX * camX, rDY = dirY + planeY * camX;
        int mX = (int)posX, mY = (int)posY, stX = (rDX < 0) ? -1 : 1, stY = (rDY < 0) ? -1 : 1, hit = 0, side = 0;
        float dDX = (rDX == 0) ? 1e30f : fabsf(1.0f / rDX), dDY = (rDY == 0) ? 1e30f : fabsf(1.0f / rDY);
        float sDX = (rDX < 0) ? (posX - mX) * dDX : (mX + 1.0f - posX) * dDX;
        float sDY = (rDY < 0) ? (posY - mY) * dDY : (mY + 1.0f - posY) * dDY;

        int steps = 0, rampHit = 0; float rampDist = 0, rampFrac = 0;
        while (!hit && steps < 22) {
            if (sDX < sDY) { sDX += dDX; mX += stX; side = 0; } else { sDY += dDY; mY += stY; side = 1; }
            if (mX < 0 || mX >= MAP_SIZE || mY < 0 || mY >= MAP_SIZE) { hit = 1; break; }
            uint8_t cell = worldMap[currentFloor][mX][mY];

            if (cell == 10 && !rampHit) {
                rampHit = 1; rampDist = max(0.1f, (side == 0) ? (sDX - dDX) : (sDY - dDY));
                rampFrac = constrain((mX - 52.0f) / 5.0f, 0.1f, 1.0f);
                if (currentFloor == 1) rampFrac = 1.0f - rampFrac;
            }
            if (cell == 12) {
                float dDoor = sqrtf((posX - mX - 0.5f) * (posX - mX - 0.5f) + (posY - mY - 0.5f) * (posY - mY - 0.5f));
                if (dDoor >= 2.6f) hit = 12;
            } else if (cell != 0 && cell != 4 && cell != 7 && cell != 10) hit = cell;
            if (x == tftWidth / 2 && cell == 7 && (sDX < 2.2f || sDY < 2.2f)) { lookObj = 7; lookMX = mX; lookMY = mY; }
            steps++;
        }

        float dist = max(0.1f, (side == 0) ? (sDX - dDX) : (sDY - dDY));
        zBuffer[x] = zBuffer[x + 1] = dist;
        if (x == tftWidth / 2 && dist < 2.3f && (hit == 6 || hit == 8)) { lookObj = hit; lookMX = mX; lookMY = mY; }
        if (!hit && !rampHit) continue;

        if (hit) {
            float wX = (side == 0) ? (posY + dist * rDY) : (posX + dist * rDX); wX -= floorf(wX);
            int tx = (int)(wX * 16.0f), lH = (int)(vH / dist);
            int dS = max(0, -lH / 2 + vH / 2 + pOff), dE = min(vH - 1, lH / 2 + vH / 2 + pOff), len = dE - dS;
            if (len > 0) {
                uint16_t bc = NB_GRAY;
                if (hit == 1 || hit == 16) bc = (currentFloor == 0) ? ((tx == 0 || tx == 8) ? 0x39E7 : 0x5AEB) : ((tx == 0 || tx == 8) ? 0xAD55 : NB_CREAM);
                
                 else if (hit == 3) {
                    // Thân cột bê tông xám sáng đặc 100% (tương phản rõ với nền tối)
                    bc = (tx == 0 || tx == 15) ? 0x4208 : 0x8410;
                }
                else if (hit == 6) bc = (tx == 12) ? NB_YELLOW : NB_GREEN;
                else if (hit == 8) bc = ((tx >= 5 && tx <= 10)) ? (blackout ? NB_RED : NB_CYAN) : NB_DARKGRAY;
                else if (hit == 9) bc = ((tx >= 5 && tx <= 10)) ? NB_GREEN : NB_DARKGRAY;
                else if (hit == 12) bc = (tx == 0 || tx == 7 || tx == 8 || tx == 15) ? NB_WHITE : NB_CYAN;
                else if (hit == 13) bc = (tx % 4 < 2) ? NB_GREEN : NB_WHITE;
                else if (hit == 14) bc = (tx >= 4 && tx <= 11) ? NB_CYAN : 0x780F;
                else if (hit == 15) bc = ((tx / 2) % 2 == 0) ? NB_ORANGE : NB_WHITE;
                else if (hit == 17) bc = (tx == 1 || tx == 14) ? NB_DARKGRAY : NB_WOOD;
                else if (hit == 18) bc = (tx >= 4 && tx <= 11) ? NB_CYAN : NB_RED;
                else if (hit == 19) bc = ((tx / 3) % 2 == 0) ? NB_ORANGE : NB_WHITE; // Coc tieu giao thong cam-trang
                else if (hit == 20) bc = (tx == 0 || tx == 15 || tx == 7) ? NB_BROWN : NB_WOOD; // Thung hang kho
                else if (hit == 21) bc = (tx >= 5 && tx <= 10) ? NB_DARKGRAY : NB_YELLOW; // Xe nang Forklift
                else if (hit == 22) bc = (tx >= 3 && tx <= 12) ? NB_GREEN : NB_BROWN; // Chau cay xanh
                else if (hit == 23) bc = (tx >= 5 && tx <= 10) ? NB_BLACK : NB_GRAY; // Thung rac cong cong
                else if (hit == 24) bc = (tx == 0 || tx == 15) ? NB_DARKGRAY : ((tx >= 3 && tx <= 12) ? NB_CYAN : NB_WHITE); // Bien quang cao ki-ot
                else if (hit == 25) bc = (tx == 7 || tx == 8) ? NB_DARKGRAY : NB_CREAM; // Ban an khu am thuc
                else if (hit == 2) {
                    uint16_t carColors[4] = {NB_BLUE, NB_RED, NB_YELLOW, NB_CREAM};
                    uint16_t body = carColors[(mX + mY) & 3];
                    bc = (currentFloor == 0) ? ((tx >= 4 && tx <= 11) ? 0x18E3 : body) : ((tx % 4 == 0) ? NB_BROWN : NB_WOOD);
                }
                
                spr.fillRect(x, dS, 2, len, shadeCol(bc, dist, side == 1, camX, 0.0f));
                
                

                // Vẽ dải băng phản quang vàng - đen ở 1/3 dưới chân cột (không bao giờ xuyên thấu!)
                if (hit == 3 && len > 6) {
                    uint16_t stripe = (tx % 4 < 2) ? NB_YELLOW : 0x18E3;
                    int bandY = dS + (len * 2) / 3;
                    spr.fillRect(x, bandY, 2, dE - bandY, shadeCol(stripe, dist, side == 1, camX, 0.0f));
                }

                if (hit == 16 && tx >= 4 && tx <= 11 && len > 10) {
                    int pTop = dS + len / 4, pH = len / 2;
                    uint16_t pCol = (tx == 4 || tx == 11) ? NB_BROWN : ((tx == 7 || tx == 8) ? NB_DARKRED : NB_OLDPOSTER);
                    spr.fillRect(x, pTop, 2, pH, shadeCol(pCol, dist, side == 1, camX, 0.0f));
                }
                                if ((hit == 2 || hit == 17 || hit == 19 || hit == 22 || hit == 23 || hit == 25) && len > 6) {
                    uint16_t sky = blackout ? 0x0841 : (currentFloor == 0 ? 0x2104 : 0x4228);
                    int cutRatio = (hit == 2 || hit == 22) ? 2 : 3; // Xe & chau cay cao 1/2, ghe/coc/thung rac cao 1/3
                    spr.fillRect(x, dS, 2, (len * (cutRatio - 1)) / cutRatio, sky);
                                }
                
                if (dist < 2.3f && (hit == 6 || (hit == 8 && blackout)) && mX == lookMX && mY == lookMY) {
                    uint16_t glow = (hit == 8) ? NB_YELLOW : NB_WHITE;
                    if (tx == 0 || tx == 15) spr.fillRect(x, dS, 2, len, glow);
                    spr.drawFastHLine(x, dS, 2, glow); spr.drawFastHLine(x, dE, 2, glow);
                }
            }
        }
        if (rampHit && (!hit || rampDist < dist)) {
            int rLH = (int)(vH / rampDist), rBottom = min(vH - 1, rLH / 2 + vH / 2 + pOff);
            int rHeight = max(4, (int)(rLH * rampFrac)), rTop = max(0, rBottom - rHeight), drawLen = rBottom - rTop;
            if (drawLen > 0) {
                spr.fillRect(x, rTop, 2, drawLen, shadeCol(0x3186, rampDist, side == 1, camX, 0.0f));
                spr.fillRect(x, rTop, 2, 2, shadeCol((currentFloor == 0) ? NB_CYAN : NB_ORANGE, rampDist, false, camX, 0.0f));
            }
        }
    }
     int ord[MAX_BOTS] = {0, 1, 2, 3}; float dSq[MAX_BOTS];
    for (int i = 0; i < MAX_BOTS; i++) {
        dSq[i] = (bots[i].floor == currentFloor) ? ((posX - bots[i].x) * (posX - bots[i].x) + (posY - bots[i].y) * (posY - bots[i].y)) : 9999.0f;
        float d = sqrtf(dSq[i]); if (d < minD) minD = d;
    }
    for (int i = 0; i < MAX_BOTS - 1; i++) for (int j = i + 1; j < MAX_BOTS; j++) if (dSq[ord[i]] < dSq[ord[j]]) { int t = ord[i]; ord[i] = ord[j]; ord[j] = t; }
    for (int i = 0; i < MAX_BOTS; i++) {
        int id = ord[i]; if (bots[id].floor != currentFloor) continue;
        float sx = bots[id].x - posX, sy = bots[id].y - posY, inv = 1.0f / (planeX * dirY - dirX * planeY);
        float tx = inv * (dirY * sx - dirX * sy), ty = inv * (-planeY * sx + planeX * sy);
        if (ty > 0.15f && ty < 22.0f) {
            int scX = (int)((tftWidth / 2) * (1 + tx / ty)), sH = abs((int)(vH / ty));
            drawBot(bots[id].type, scX - sH / 2, vH / 2 - sH / 2 + pOff, sH, sH, ty, (float)scX);
        }
    }
    for (int i = 0; i < MAX_PLAYERS; i++) {
        if (!allies[i].alive || allies[i].floor != currentFloor) continue;
        float sx = allies[i].x - posX, sy = allies[i].y - posY, inv = 1.0f / (planeX * dirY - dirX * planeY);
        float tx = inv * (dirY * sx - dirX * sy), ty = inv * (-planeY * sx + planeX * sy);
        if (ty > 0.2f && ty < 22.0f) {
            int scX = (int)((tftWidth / 2) * (1 + tx / ty)), sH = abs((int)(vH / ty));
            drawAlly(i, scX, sH, ty, pOff, vH);
        }
    }

    drawChaseStatic(minD, vH);

    int cx = tftWidth / 2, cy = vH / 2;
    spr.drawFastHLine(cx - 4, cy, 9, flashlightOn ? NB_WHITE : NB_GRAY);
    spr.drawFastVLine(cx, cy - 4, 9, flashlightOn ? NB_WHITE : NB_GRAY);

    if (repairProg > 0) {
        int bw = 80, bx = cx - 40, by = cy - 16;
        spr.drawRect(bx - 2, by - 2, bw + 4, 14, NB_WHITE); spr.fillRect(bx, by, (bw * repairProg) / 100, 10, NB_YELLOW);
        spr.setTextColor(NB_WHITE); spr.setCursor(bx + 6, by + 16); spr.printf("SUA HOP %d/3...", fixedBoxes + 1);
    } else if (lookObj == 6 || lookObj == 7) {
        spr.setTextColor(NB_WHITE); spr.setCursor(cx - 42, vH - 12); spr.print("[DUOI]: MO/DONG CUA");
    } else if (lookObj == 8 && blackout) {
        spr.setTextColor(NB_YELLOW); spr.setCursor(cx - 45, vH - 12); spr.print("[GIU DUOI]: SUA DIEN");
    }

    int mmX = tftWidth - 35, mmY = 3; spr.fillRect(mmX - 1, mmY - 1, 34, 34, NB_BLACK); spr.drawRect(mmX - 1, mmY - 1, 34, 34, NB_GRAY);
    for (int r = 0; r < MAP_SIZE; r += 2) for (int c = 0; c < MAP_SIZE; c += 2) {
        uint8_t cell = worldMap[currentFloor][r][c];
        if (cell) {
            uint16_t mc = NB_DARKGRAY;
            if (cell == 4 || cell == 6 || cell == 7 || cell == 22) mc = NB_GREEN;
            else if (cell == 8) mc = NB_RED;
            else if (cell == 10 || cell == 12) mc = NB_CYAN;
            else if (cell == 2 || cell == 21) mc = NB_BLUE;
            else if (cell == 17 || cell == 20 || cell == 25) mc = NB_WOOD;
            spr.drawPixel(mmX + c / 2, mmY + r / 2, mc);
        }
    }

    spr.fillRect(mmX + (int)posY / 2, mmY + (int)posX / 2, 2, 2, NB_YELLOW);
        for (int i = 0; i < MAX_PLAYERS; i++) if (allies[i].alive && allies[i].floor == currentFloor) spr.fillRect(mmX + (int)allies[i].y / 2, mmY + (int)allies[i].x / 2, 2, 2, NB_CYAN);
    
    for (int i = 0; i < MAX_BOTS; i++) if (bots[i].floor == currentFloor) spr.fillRect(mmX + (int)bots[i].y / 2, mmY + (int)bots[i].x / 2, 2, 2, NB_RED);

    spr.fillRect(0, vH, tftWidth, 12, NB_BLACK); spr.setTextSize(1); spr.setTextColor(NB_WHITE, NB_BLACK); spr.setCursor(3, vH + 2); spr.printf("T%d %ds", currentFloor + 1, surviveSec);
    spr.setCursor(54, vH + 2);
    if (inSafeZone) { spr.setTextColor(NB_GREEN, NB_BLACK); spr.print("[SAFE ROOM]"); }
    else if (blackout) { spr.setTextColor(NB_RED, NB_BLACK); spr.printf("DIEN:%d/3", fixedBoxes); }
    else if (bhopCombo > 0) { spr.setTextColor(NB_YELLOW, NB_BLACK); spr.printf("BHOP x%d", bhopCombo); }
    else { spr.setTextColor(flashlightOn ? NB_CYAN : NB_GRAY, NB_BLACK); spr.print(flashlightOn ? "DEN:BAT" : "DEN:TAT"); }
    if (escHoldProg > 0) { int bw = tftWidth - 40; spr.fillRect(18, 20, bw + 4, 16, NB_BLACK); spr.drawRect(18, 20, bw + 4, 16, NB_RED); spr.fillRect(20, 22, (bw * escHoldProg) / 100, 12, NB_RED); }
    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
}

static void drawNbMenu() {
    spr.fillSprite(NB_BLACK);
    spr.fillRect(6, 6, tftWidth - 12, 20, NB_RED);
    spr.setTextSize(1);
    spr.setTextColor(NB_WHITE, NB_RED);
    spr.setCursor(tftWidth / 2 - 48, 12);
    spr.print("NICO'S NEXTBOTS 3D");

    if (nbState == NB_START) {
        const char* items[3] = {"CHOI", "CAI DAT", "THOAT"};
        for (int i = 0; i < 3; i++) {
            int y = 38 + i * 22;
            bool sel = (menuIdx == i);
            if (sel) spr.fillRect(28, y - 4, tftWidth - 56, 16, NB_DARKRED);
            spr.drawRect(28, y - 4, tftWidth - 56, 16, sel ? NB_YELLOW : NB_GRAY);
            spr.setTextColor(sel ? NB_YELLOW : NB_WHITE, sel ? NB_DARKRED : NB_BLACK);
            spr.setCursor(tftWidth / 2 - 22, y);
            spr.print(items[i]);
        }
    } else if (nbState == NB_SETTINGS) {
        spr.setTextColor(NB_CYAN, NB_BLACK);
        spr.setCursor(tftWidth / 2 - 24, 30);
        spr.print("-- CAI DAT --");

        const char* opts[3] = {
            jumpscareEnabled ? "JUMPSCARE: BAT" : "JUMPSCARE: TAT",
            bruceConfig.soundEnabled ? "AM THANH: BAT" : "AM THANH: TAT",
            "< QUAY LAI"
        };
        for (int i = 0; i < 3; i++) {
            int y = 46 + i * 20;
            bool sel = (setIdx == i);
            if (sel) spr.fillRect(20, y - 3, tftWidth - 40, 15, 0x18E3);
            spr.setTextColor(sel ? NB_YELLOW : NB_WHITE, sel ? 0x18E3 : NB_BLACK);
            spr.setCursor(28, y);
            spr.print(opts[i]);
        }
    }
    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
}

void nextbot_setup() {
    flashlightOn = false; blackout = false; menuIdx = 0; setIdx = 0;
    if (!sprReady) { spr.setColorDepth(16); spr.createSprite(tftWidth, tftHeight); sprReady = true; }
    loadBotImagesFromSD();
    nbState = NB_START;
    drawNbMenu();
    nextbot_loop();
}

void nextbot_loop() {
    static unsigned long escStart = 0, lastEsc = 0, lastBeep = 0; static bool escHold = false, upLk = false, dnLk = false;
    static const float dir8X[8] = {1, -1, 0, 0, 0.707f, 0.707f, -0.707f, -0.707f}, dir8Y[8] = {0, 0, 1, -1, 0.707f, -0.707f, 0.707f, -0.707f};
    while (true) {
        unsigned long now = millis();
        if (nbEsc()) { if (!escHold) { escHold = true; escStart = now; } lastEsc = now; }
        if (escHold) {
            if (!nbEsc() && (now - lastEsc > 250)) { escHold = false; escHoldProg = 0; }
            else if ((escHoldProg = min(100, (int)((now - escStart) * 100 / 3000))) >= 100) { escHold = false; escHoldProg = 0; stopAudioPlayback(); returnToMenu = true; break; }
        }
        if (nbState == NB_START || nbState == NB_SETTINGS) {
            if (nbUp() && !upLk) {
                upLk = true; nbSfx("jump", 700, 20);
                if (nbState == NB_START) menuIdx = (menuIdx + 2) % 3;
                else setIdx = (setIdx + 2) % 3;
                drawNbMenu();
            } else if (!nbUp()) upLk = false;

            if (nbDown() && !dnLk) {
                dnLk = true; nbSfx("jump", 700, 20);
                if (nbState == NB_START) menuIdx = (menuIdx + 1) % 3;
                else setIdx = (setIdx + 1) % 3;
                drawNbMenu();
            } else if (!nbDown()) dnLk = false;

            if (check(SelPress)) {
                nbSfx("jump", 950, 35);
                if (nbState == NB_START) {
                    if (menuIdx == 0) { resetNb(); lastBlackoutRoll = millis(); }
                    else if (menuIdx == 1) { nbState = NB_SETTINGS; setIdx = 0; drawNbMenu(); }
                    else { stopAudioPlayback(); returnToMenu = true; break; }
                } else {
                    if (setIdx == 0) jumpscareEnabled = !jumpscareEnabled;
                    else if (setIdx == 1) bruceConfig.soundEnabled = !bruceConfig.soundEnabled;
                    else nbState = NB_START;
                    drawNbMenu();
                }
            }
            delay(1); continue;
        }

        if (nbState == NB_JUMPSCARE) {
            unsigned long el = now - jumpscareStart;
            if (el < 1200) {
                bool flash = ((el / 55) % 2 == 0);
                spr.fillSprite(flash ? NB_RED : NB_BLACK);
                int jx = tftWidth / 2 - 48 + ((int)(fastRand() % 17) - 8);
                int jy = (tftHeight - 96) / 2 + ((int)(fastRand() % 17) - 8);
                bool oldBo = blackout; blackout = false;
                drawBot(killerType, jx, jy, 96, 96, 0.05f, tftWidth / 2.0f);
                blackout = oldBo;
                for (int s = 0; s < 40; s++) spr.drawFastHLine(fastRand() % (tftWidth - 10), fastRand() % tftHeight, 8, flash ? NB_WHITE : NB_RED);
                tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
            } else {
                nbState = NB_OVER;
                spr.fillSprite(NB_DARKRED);
                spr.setTextColor(NB_WHITE, NB_DARKRED); spr.setCursor(tftWidth / 2 - 42, tftHeight / 2 - 22); spr.print("BAN DA BI BAT!");
                spr.setTextColor(NB_YELLOW, NB_DARKRED); spr.setCursor(tftWidth / 2 - 48, tftHeight / 2 - 6); spr.printf("SONG SOT: %d GIAY", surviveSec);
                spr.setTextColor(NB_CYAN, NB_DARKRED); spr.setCursor(tftWidth / 2 - 54, tftHeight / 2 + 14); spr.print("OK: Choi lai | DUOI: Menu");
                tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
            }
            delay(1); continue;
        }

        if (nbState == NB_OVER) {
            if (check(SelPress)) { nbSfx("jump", 900, 40); resetNb(); lastBlackoutRoll = millis(); }
            else if (nbDown() && !dnLk) { dnLk = true; nbState = NB_START; drawNbMenu(); }
            else if (!nbDown()) dnLk = false;
            delay(1); continue;
        }

        surviveSec = (now - startTime) / 1000;
        // Ti le mat dien 10% (kiem tra ngau nhien moi 15 giay)
        if (!blackout && (now - lastBlackoutRoll >= 15000)) {
            lastBlackoutRoll = now;
            if ((fastRand() % 100) < 10) {
                blackout = true; fixedBoxes = 0;
                worldMap[0][12][18] = worldMap[0][36][12] = worldMap[1][20][31] = 8;
                nbSfx("alert", 160, 250);
            }
        }

        bool dn = nbDown();
        if (dn) {
            if (lookObj == 8 && blackout && lookMX >= 0) {
                repairProg = min(100, repairProg + 3);
                if (repairProg >= 100) {
                    worldMap[currentFloor][lookMX][lookMY] = 9;
                    fixedBoxes++; repairProg = 0; nbSfx("jump", 900 + fixedBoxes * 150, 80);
                    if (fixedBoxes >= 3) { blackout = false; nextBlackoutTime = now + 45000; }
                }
            } else if (!dnLk) {
                dnLk = true;
                if ((lookObj == 6 || lookObj == 7) && lookMX >= 0) { worldMap[currentFloor][lookMX][lookMY] = (lookObj == 6) ? 7 : 6; nbSfx("jump", 500, 35); }
                else { flashlightOn = !flashlightOn; nbSfx("jump", flashlightOn ? 800 : 400, 20); }
            }
        } else { dnLk = false; repairProg = 0; }

        float rot = nbLeft() ? -0.22f : (nbRight() ? 0.22f : 0.0f);
        if (rot != 0.0f) { float odx = dirX, opx = planeX; dirX = dirX * cosf(rot) - dirY * sinf(rot); dirY = odx * sinf(rot) + dirY * cosf(rot); planeX = planeX * cosf(rot) - planeY * sinf(rot); planeY = opx * sinf(rot) + planeY * cosf(rot); }
        bool up = nbUp();
        if (up && !upLk && jumpZ == 0.0f) { upLk = true; jumpVel = 0.14f; bhopCombo = (now - landTime < 380) ? min(5, bhopCombo + 1) : 1; nbSfx("jump", 600 + bhopCombo * 120, 25); }
        else if (!up) upLk = false;
        if (jumpZ > 0.0f || jumpVel != 0.0f) { jumpZ += jumpVel; jumpVel -= 0.018f; if (jumpZ <= 0.0f) { jumpZ = 0; jumpVel = 0; landTime = now; } }
        else if (now - landTime > 420) bhopCombo = 0;

        float spd = 0.095f + bhopCombo * 0.025f;
        if (nbOk()) {
            float nx = posX + dirX * spd, ny = posY + dirY * spd;
            uint8_t cx = worldMap[currentFloor][(int)nx][(int)posY], cy = worldMap[currentFloor][(int)posX][(int)ny];
            if (cx == 28 || cy == 28) {
                nbSfx("alert", 110, 300);
                if (currentFloor == 0) {
                    currentFloor = 2; playerZ = 2.0f; posX = 3.5f; posY = 3.5f; // Bi hut Noclip vao Backrooms
                } else {
                    currentFloor = 0; playerZ = 0.0f; posX = 2.5f; posY = 2.5f; // Thoat khoi Backrooms ve Tang 1
                }
            } else {
                if (cx == 0 || cx == 4 || cx == 7 || cx == 10 || cx == 12) posX = nx;
                if (cy == 0 || cy == 4 || cy == 7 || cy == 10 || cy == 12) posY = ny;
            }
        }
        int pr = (int)posX, pc = (int)posY;
        if (currentFloor != 2 && pr >= 52 && pr <= 57 && pc >= 30 && pc <= 33) {
            playerZ = constrain((posX - 52.0f) / 5.0f, 0.0f, 1.0f);
            currentFloor = (playerZ >= 0.5f) ? 1 : 0;
        } else { playerZ = (float)currentFloor; }

        inSafeZone = (worldMap[currentFloor][(int)posX][(int)posY] == 4);
        // AI 3 Bot Player: Tu chay tron Nextbot, chuyen tang & hoi sinh sau 8 giay
        for (int p = 0; p < MAX_PLAYERS; p++) {
            if (!allies[p].alive) {
                if (now >= allies[p].respawnTime) {
                    allies[p].alive = true;
                    allies[p].floor = random(2);
                    allies[p].x = (allies[p].floor == 0) ? 2.5f : 2.5f;
                    allies[p].y = (allies[p].floor == 0) ? 2.5f : (MAP_SIZE - 3.5f);
                }
                continue;
            }
            if (allies[p].floor != currentFloor && (surviveSec % 10 == 0) && (fastRand() % 20 == 0)) allies[p].floor = currentFloor;
            float bestSc = -9999.0f; int bDir = -1;
            for (int k = 0; k < 8; k++) {
                float nx = allies[p].x + dir8X[k] * 0.088f, ny = allies[p].y + dir8Y[k] * 0.088f;
                uint8_t c = worldMap[allies[p].floor][(int)nx][(int)ny];
                if (c == 0 || c == 4 || c == 12) {
                    float minB = 99.0f;
                    for (int b = 0; b < MAX_BOTS; b++) if (bots[b].floor == allies[p].floor) {
                        float bd = sqrtf((nx - bots[b].x) * (nx - bots[b].x) + (ny - bots[b].y) * (ny - bots[b].y));
                        if (bd < minB) minB = bd;
                    }
                    float sc = minB + ((fastRand() % 10) * 0.05f);
                    if (sc > bestSc) { bestSc = sc; bDir = k; }
                }
            }
            if (bDir != -1) { allies[p].x += dir8X[bDir] * 0.088f; allies[p].y += dir8Y[bDir] * 0.088f; }
            for (int b = 0; b < MAX_BOTS; b++) {
                if (bots[b].floor == allies[p].floor && worldMap[allies[p].floor][(int)allies[p].x][(int)allies[p].y] != 4) {
                    float bd = sqrtf((allies[p].x - bots[b].x) * (allies[p].x - bots[b].x) + (allies[p].y - bots[b].y) * (allies[p].y - bots[b].y));
                    if (bd < 0.5f) { allies[p].alive = false; allies[p].respawnTime = now + 8000; nbSfx("alert", 480, 40); break; }
                }
            }
        }

        float nearD = 99.0f;
        for (int i = 0; i < MAX_BOTS; i++) {
            if (bots[i].floor != currentFloor && (surviveSec % 6 == 0)) bots[i].floor = currentFloor;
            if (bots[i].floor != currentFloor) continue;
            float dx = posX - bots[i].x, dy = posY - bots[i].y, d = sqrtf(dx * dx + dy * dy); if (d < nearD) nearD = d;
            float bSpd = bots[i].speed + min(0.045f, surviveSec * 0.0005f);
            if (d > 0.05f) {
                int bestDir = -1; float bestScore = inSafeZone ? -9999.0f : 9999.0f;
                for (int k = 0; k < 8; k++) {
                    float nx = bots[i].x + dir8X[k] * bSpd, ny = bots[i].y + dir8Y[k] * bSpd;
                    int cellX = (int)nx, cellY = (int)ny;
                    uint8_t bc = worldMap[currentFloor][cellX][cellY];
                    bool canPushCar = (currentFloor == 0 && bc == 2 && !inSafeZone);
                    if (bc == 0 || bc == 12 || canPushCar) {
                        float nd = sqrtf((posX - nx) * (posX - nx) + (posY - ny) * (posY - ny));
                        if ((!inSafeZone && nd < bestScore) || (inSafeZone && nd > bestScore)) { bestScore = nd; bestDir = k; }
                    }
                }
                if (bestDir != -1) {
                    float nx = bots[i].x + dir8X[bestDir] * bSpd, ny = bots[i].y + dir8Y[bestDir] * bSpd;
                    int cx = (int)nx, cy = (int)ny;
                    if (currentFloor == 0 && worldMap[0][cx][cy] == 2) {
                        int sx = (dir8X[bestDir] > 0.3f) ? 1 : ((dir8X[bestDir] < -0.3f) ? -1 : 0);
                        int sy = (dir8Y[bestDir] > 0.3f) ? 1 : ((dir8Y[bestDir] < -0.3f) ? -1 : 0);
                        int tx = cx + sx, ty = cy + sy;
                        if (tx > 1 && tx < MAP_SIZE - 2 && ty > 1 && ty < MAP_SIZE - 2 && worldMap[0][tx][ty] == 0) {
                            worldMap[0][tx][ty] = 2;
                            worldMap[0][cx][cy] = 0;
                            nbSfx("alert", 140, 60);
                        } else {
                            continue; // Xe bi ket tuong thi bot khong xuyen qua
                        }
                    }
                    bots[i].x = nx; bots[i].y = ny;
                }

            }
            if (d < 0.48f && !inSafeZone) {
                killerType = bots[i].type;
                nbSfx("jumpscare", 150, 450);
                if (jumpscareEnabled) {
                    nbState = NB_JUMPSCARE;
                    jumpscareStart = now;
                } else {
                    nbState = NB_OVER;
                    spr.fillSprite(NB_DARKRED);
                    spr.setTextColor(NB_WHITE, NB_DARKRED); spr.setCursor(tftWidth / 2 - 42, tftHeight / 2 - 22); spr.print("BAN DA BI BAT!");
                    spr.setTextColor(NB_YELLOW, NB_DARKRED); spr.setCursor(tftWidth / 2 - 48, tftHeight / 2 - 6); spr.printf("SONG SOT: %d GIAY", surviveSec);
                    spr.setTextColor(NB_CYAN, NB_DARKRED); spr.setCursor(tftWidth / 2 - 54, tftHeight / 2 + 14); spr.print("OK: Choi lai | DUOI: Menu");
                    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
                }
                break;
            }

        }
if (nbState == NB_PLAY && nearD < 4.8f && !inSafeZone && (now - lastBeep > (unsigned long)(nearD * 150))) { lastBeep = now; nbSfx("alert", 320, 20); }
if (nbState == NB_PLAY) render3D();
delay(1);
}
}
