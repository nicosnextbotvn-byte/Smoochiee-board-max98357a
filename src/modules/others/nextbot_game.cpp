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
#define MAP_SIZE 32
#define MAX_BOTS 4

// 0:Duong, 1:Tuong, 2:Xe hoi/Thung hang, 3:Cot, 4:San SafeZone, 6:Cua Dong, 7:Cua Mo, 8:Hop Dien Hong, 9:Hop Dien Da Sua, 10:Duong Doc Len/Xuong Tang
static uint8_t worldMap[2][MAP_SIZE][MAP_SIZE];
static uint16_t botTex[MAX_BOTS][32 * 32];
static bool botTexLoaded[MAX_BOTS] = {false, false, false, false};

struct Nextbot { float x, y; int type; float speed; int floor; };
enum NbState { NB_START, NB_PLAY, NB_OVER };
static TFT_eSPI nbHost = TFT_eSPI();
static TFT_eSprite spr = TFT_eSprite(&nbHost);
static bool sprReady = false, inSafeZone = false, flashlightOn = true, blackout = false;
static NbState nbState = NB_START;
static int currentFloor = 0, fixedBoxes = 0; // 0: Bai do xe Tang 1, 1: Kho hang & Bai xe Tang 2
static float posX = 6.5f, posY = 2.5f, dirX = 1.0f, dirY = 0.0f, planeX = 0.0f, planeY = 0.66f, jumpZ = 0.0f, jumpVel = 0.0f;
static int bhopCombo = 0, surviveSec = 0, escHoldProg = 0, repairProg = 0, lookObj = 0, lookMX = -1, lookMY = -1;
static unsigned long landTime = 0, startTime = 0, nextBlackoutTime = 0, rampCooldown = 0;
static Nextbot bots[MAX_BOTS];
static float zBuffer[320];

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



// 0:Trong, 1:Tuong, 2:Xe hoi/Thung hang, 3:Cot, 4:San SafeZone, 6:Cua Dong, 7:Cua Mo, 8:Hop Dien Hong, 9:Hop Dien Sua, 10:Duong Doc (Ramp)

static float playerZ = 0.0f; // 0.0 = Tang 1, 1.0 = Tang 2 (tang dan muot ma khi leo doc!)

static void buildDualFloorMap() {
    memset(worldMap, 0, sizeof(worldMap));
    for (int f = 0; f < 2; f++) {
        for (int i = 0; i < MAP_SIZE; i++) {
            worldMap[f][0][i] = worldMap[f][MAP_SIZE - 1][i] = 1;
            worldMap[f][i][0] = worldMap[f][i][MAP_SIZE - 1] = 1;
        }
    }
    // TANG 1: Bai do xe lon
    for (int r = 6; r < MAP_SIZE - 6; r += 5) for (int c = 6; c < MAP_SIZE - 6; c += 5) worldMap[0][r][c] = 3;
    for (int r = 6; r < MAP_SIZE - 7; r += 5) for (int c = 8; c < MAP_SIZE - 8; c += 5) { worldMap[0][r][c] = 2; worldMap[0][r][c + 1] = 2; }

    // TANG 2 (Nam ngay phia tren Tang 1): San kho hang bao quanh + Gieng troi o giua de nhin xuong Tang 1!
    for (int r = 1; r < MAP_SIZE - 1; r++) {
        for (int c = 1; c < MAP_SIZE - 1; c++) {
            // Tao hanh lang san Tang 2 rong 8 o bao quanh gieng troi trung tam
            if (r < 9 || r > MAP_SIZE - 10 || c < 9 || c > MAP_SIZE - 10) {
                if ((r % 6 == 0) && (c % 5 == 0)) worldMap[1][r][c] = 2; // Thung hang tren Tang 2
            }
        }
    }

    // DUONG DOC XE CHAY (RAMP) NOI THANG TU TANG 1 LEN TANG 2 (Khong cong, leo muot 5 o!)
    // Tu hang 24 den hang 28, cot 14..17
    for (int r = 24; r <= 28; r++) {
        for (int c = 14; c <= 17; c++) {
            worldMap[0][r][c] = 10; // O duong doc
            worldMap[1][r][c] = 10; // Thong len san Tang 2
        }
    }

    // Phong Safe Zone Tang 1 & Tang 2
    for (int r = 1; r < 5; r++) for (int c = 1; c < 5; c++) worldMap[0][r][c] = (r == 4 || c == 4) ? 1 : 4;
    worldMap[0][4][2] = 6; // Cua Safe Zone Tang 1

    for (int r = 1; r < 5; r++) for (int c = MAP_SIZE - 5; c < MAP_SIZE - 1; c++) worldMap[1][r][c] = (r == 4 || c == MAP_SIZE - 5) ? 1 : 4;
    worldMap[1][4][MAP_SIZE - 3] = 6; // Cua Safe Zone Tang 2

    // 3 Hop cau dao sua dien
    worldMap[0][6][11] = 8;
    worldMap[0][16][6] = 8;
    worldMap[1][4][15] = 8; // 1 hop dien nam ngay tren Tang 2!
}


static uint16_t shadeCol(uint16_t col, float d, bool dark, float beamBoost) {
    float baseLight = blackout ? (flashlightOn ? (1.15f / (1.0f + d * d * 0.14f)) * beamBoost : 0.04f)
                               : (1.0f / (1.0f + d * d * 0.045f));
    if (dark) baseLight *= 0.75f;
    float f = constrain(baseLight, blackout ? 0.02f : 0.12f, 1.0f);
    return ((uint8_t)(((col >> 11) & 0x1F) * f) << 11) | ((uint8_t)(((col >> 5) & 0x3F) * f) << 5) | (uint8_t)((col & 0x1F) * f);
}

static void drawBot(int t, int x0, int y0, int w, int h, float dist) {
    if (w < 3 || h < 3) return;
    int sX = max(0, x0), eX = min((int)tftWidth, x0 + w), sY = max(0, y0), eY = min((int)tftHeight - 12, y0 + h);
    if (botTexLoaded[t]) {
        for (int px = sX; px < eX; px++) {
            if (dist >= zBuffer[px]) continue;
            int tx = ((px - x0) * 32) / w;
            for (int py = sY; py < eY; py++) {
                int ty = ((py - y0) * 32) / h;
                uint16_t col = botTex[t][ty * 32 + tx]; col = (col >> 8) | (col << 8);
                if (col != 0x0000) spr.drawPixel(px, py, col);
            }
        }
        return;
    }
    int midX = constrain(x0 + w / 2, 0, tftWidth - 1);
    if (dist >= zBuffer[midX] || eY <= sY) return;
    uint16_t bg = (t == 0) ? 0x18E3 : (t == 1) ? NB_DARKRED : (t == 2) ? NB_BLUE : NB_WHITE;
    spr.fillRect(sX, sY, eX - sX, eY - sY, bg);
    int ew = max(2, w / 4), eh = max(2, h / 5);
    uint16_t ec = (t == 1) ? NB_YELLOW : (t == 3) ? NB_BLACK : NB_WHITE;
    spr.fillRect(x0 + w / 5, y0 + h / 4, ew, eh, ec); spr.fillRect(x0 + w - w / 5 - ew, y0 + h / 4, ew, eh, ec);
}

static void resetNb() {
    fixedBoxes = 0; blackout = false; flashlightOn = true; repairProg = 0;
    buildDualFloorMap();
    nbState = NB_PLAY; posX = 6.5f; posY = 2.5f; dirX = 1.0f; dirY = 0.0f; planeX = 0.0f; planeY = 0.66f;
    jumpZ = 0; jumpVel = 0; bhopCombo = 0; startTime = millis(); nextBlackoutTime = startTime + 35000; surviveSec = 0;
    // Tang toc do bot len dang ke (0.082 -> 0.105) de duoi rat hon!
    bots[0] = {28.5f, 22.5f, 0, 0.082f, 0};
    bots[1] = {28.5f, 4.5f,  1, 0.090f, 0};
    bots[2] = {4.5f,  28.5f, 2, 0.105f, 0};
    bots[3] = {16.5f, 16.5f, 3, 0.086f, 1}; // Con thu 4 tuan tra san o Tang 2
}

static void render3D() {
    int vH = tftHeight - 12, pOff = (int)(jumpZ * 26.0f), hor = constrain(vH / 2 + pOff, 0, vH);
    spr.fillRect(0, 0, tftWidth, hor, blackout ? 0x0000 : (currentFloor == 0 ? 0x18E3 : 0x2104));
    if (!blackout && hor > 10) {
        spr.fillRect(tftWidth / 2 - 36, hor / 4, 72, 2, NB_WHITE);
        spr.fillRect(tftWidth / 2 - 22, (hor * 2) / 3, 44, 2, 0xCE79);
    }
    spr.fillRect(0, hor, tftWidth, vH - hor, blackout ? (flashlightOn ? 0x1082 : 0x0000) : (currentFloor == 0 ? 0x2945 : 0x3186));

    lookObj = 0; lookMX = -1; lookMY = -1;
    for (int x = 0; x < tftWidth; x += 2) {
        float camX = 2.0f * x / (float)tftWidth - 1.0f, rDX = dirX + planeX * camX, rDY = dirY + planeY * camX;
        int mX = (int)posX, mY = (int)posY, stX = (rDX < 0) ? -1 : 1, stY = (rDY < 0) ? -1 : 1, hit = 0, side = 0;
        float dDX = (rDX == 0) ? 1e30f : fabsf(1.0f / rDX), dDY = (rDY == 0) ? 1e30f : fabsf(1.0f / rDY);
        float sDX = (rDX < 0) ? (posX - mX) * dDX : (mX + 1.0f - posX) * dDX;
        float sDY = (rDY < 0) ? (posY - mY) * dDY : (mY + 1.0f - posY) * dDY;
        int steps = 0;
                int rampHit = 0; float rampDist = 0, rampFrac = 0;
        while (!hit && steps < 18) {
            if (sDX < sDY) { sDX += dDX; mX += stX; side = 0; } else { sDY += dDY; mY += stY; side = 1; }
            if (mX < 0 || mX >= MAP_SIZE || mY < 0 || mY >= MAP_SIZE) { hit = 1; break; }
            uint8_t cell = worldMap[currentFloor][mX][mY];

            if (cell == 10 && !rampHit) {
                rampHit = 1;
                rampDist = max(0.1f, (side == 0) ? (sDX - dDX) : (sDY - dDY));
                rampFrac = constrain((mX - 22.0f) / 4.0f, 0.1f, 1.0f);
                if (currentFloor == 1) rampFrac = 1.0f - rampFrac;
            }

            if (cell != 0 && cell != 4 && cell != 7 && cell != 10) hit = cell;
            if (x == tftWidth / 2 && cell == 7 && (sDX < 2.2f || sDY < 2.2f)) { lookObj = 7; lookMX = mX; lookMY = mY; }
            steps++;
        }

        float dist = max(0.1f, (side == 0) ? (sDX - dDX) : (sDY - dDY));
        zBuffer[x] = zBuffer[x + 1] = dist;
        if (x == tftWidth / 2 && dist < 2.3f && (hit == 6 || hit == 8)) { lookObj = hit; lookMX = mX; lookMY = mY; }
        if (!hit && !rampHit) continue;
        

        float wX = (side == 0) ? (posY + dist * rDY) : (posX + dist * rDX); wX -= floorf(wX);
        int tx = (int)(wX * 16.0f), lH = (int)(vH / dist);
        int dS = max(0, -lH / 2 + vH / 2 + pOff), dE = min(vH - 1, lH / 2 + vH / 2 + pOff), len = dE - dS;
        if (len > 0) {
            float beam = max(0.15f, 1.25f - fabsf(camX) * 1.1f);
            uint16_t bc = NB_GRAY;
            if (hit == 1) bc = (tx == 0 || tx == 8) ? NB_DARKGRAY : 0x528A;
            else if (hit == 2) bc = (currentFloor == 0) ? ((tx >= 4 && tx <= 11) ? NB_BLACK : NB_BLUE) : ((tx % 4 == 0) ? NB_BROWN : NB_WOOD); // Tang 1: Xe hoi, Tang 2: Thung go kho hang
            else if (hit == 3) bc = (tx % 4 < 2) ? NB_YELLOW : NB_BLACK;
            else if (hit == 6) bc = (tx == 12) ? NB_YELLOW : NB_GREEN;
            else if (hit == 8) bc = ((tx >= 5 && tx <= 10)) ? (blackout ? NB_RED : NB_CYAN) : NB_DARKGRAY;
            else if (hit == 9) bc = ((tx >= 5 && tx <= 10)) ? NB_GREEN : NB_DARKGRAY; // Hop dien da sua xong (mau xanh)

            spr.fillRect(x, dS, 2, len, shadeCol(bc, dist, side == 1, beam));
            if (dist < 2.3f && (hit == 6 || (hit == 8 && blackout)) && mX == lookMX && mY == lookMY) {
                uint16_t glow = (hit == 8) ? NB_YELLOW : NB_WHITE;
                if (tx == 0 || tx == 15) spr.fillRect(x, dS, 2, len, glow);
                spr.drawFastHLine(x, dS, 2, glow); spr.drawFastHLine(x, dE, 2, glow);
            }
        }        
        if (rampHit && (!hit || rampDist < dist)) {
            int rLH = (int)(vH / rampDist);
            int rBottom = min(vH - 1, rLH / 2 + vH / 2 + pOff);
            int rHeight = max(4, (int)(rLH * rampFrac));
            int rTop = max(0, rBottom - rHeight);
            int drawLen = rBottom - rTop;

            if (drawLen > 0) {
                // 1. Vẽ thân cầu thang/dốc màu bê tông xám tối để làm nền
                spr.fillRect(x, rTop, 2, drawLen, shadeCol(0x3186, rampDist, side == 1, 1.0f));

                // 2. Vẽ mép trên cùng sáng rực (Cyan nếu đi lên Tầng 2, Cam nếu đi xuống Tầng 1) để thấy rõ độ dốc!
                uint16_t edgeCol = (currentFloor == 0) ? NB_CYAN : NB_ORANGE;
                spr.fillRect(x, rTop, 2, 2, shadeCol(edgeCol, rampDist, false, 1.2f));

                // 3. Kẻ các bậc thang / vạch gờ ngang chia đều theo chiều cao để tạo cảm giác leo bậc 3D
                int stepGap = max(3, rLH / 6);
                for (int sy = rTop + stepGap; sy < rBottom; sy += stepGap) {
                    spr.drawFastHLine(x, sy, 2, shadeCol(NB_YELLOW, rampDist, true, 1.0f));
                }
            }
        }
    }
    int ord[MAX_BOTS] = {0, 1, 2, 3}; float dSq[MAX_BOTS], minD = 99.0f;
    for (int i = 0; i < MAX_BOTS; i++) {
        dSq[i] = (bots[i].floor == currentFloor) ? ((posX - bots[i].x) * (posX - bots[i].x) + (posY - bots[i].y) * (posY - bots[i].y)) : 9999.0f;
        float d = sqrtf(dSq[i]); if (d < minD) minD = d;
    }
    for (int i = 0; i < MAX_BOTS - 1; i++) for (int j = i + 1; j < MAX_BOTS; j++) if (dSq[ord[i]] < dSq[ord[j]]) { int t = ord[i]; ord[i] = ord[j]; ord[j] = t; }
    for (int i = 0; i < MAX_BOTS; i++) {
        int id = ord[i]; if (bots[id].floor != currentFloor) continue;
        float sx = bots[id].x - posX, sy = bots[id].y - posY, inv = 1.0f / (planeX * dirY - dirX * planeY);
        float tx = inv * (dirY * sx - dirX * sy), ty = inv * (-planeY * sx + planeX * sy);
        if (ty > 0.15f && ty < 18.0f) {
            int scX = (int)((tftWidth / 2) * (1 + tx / ty)), sH = abs((int)(vH / ty));
            drawBot(bots[id].type, scX - sH / 2, vH / 2 - sH / 2 + pOff, sH, sH, ty);
        }
    }

    if (repairProg > 0) {
        int bw = 80, bx = tftWidth / 2 - 40, by = vH / 2 - 14;
        spr.drawRect(bx - 2, by - 2, bw + 4, 14, NB_WHITE); spr.fillRect(bx, by, (bw * repairProg) / 100, 10, NB_YELLOW);
        spr.setTextColor(NB_WHITE); spr.setCursor(bx + 6, by + 16); spr.printf("SUA HOP %d/3...", fixedBoxes + 1);
    } else if (lookObj == 6 || lookObj == 7) {
        spr.setTextColor(NB_WHITE); spr.setCursor(tftWidth / 2 - 42, vH - 12); spr.print("[DUOI]: MO/DONG CUA");
    } else if (lookObj == 8 && blackout) {
        spr.setTextColor(NB_YELLOW); spr.setCursor(tftWidth / 2 - 45, vH - 12); spr.print("[GIU DUOI]: SUA DIEN");
    }

    int mmX = tftWidth - 35, mmY = 3; spr.fillRect(mmX - 1, mmY - 1, 34, 34, NB_BLACK); spr.drawRect(mmX - 1, mmY - 1, 34, 34, NB_GRAY);
    for (int r = 0; r < MAP_SIZE; r++) for (int c = 0; c < MAP_SIZE; c++) if (worldMap[currentFloor][r][c]) spr.drawPixel(mmX + c, mmY + r, (worldMap[currentFloor][r][c] == 4 || worldMap[currentFloor][r][c] == 6 || worldMap[currentFloor][r][c] == 7) ? NB_GREEN : (worldMap[currentFloor][r][c] == 8) ? NB_RED : (worldMap[currentFloor][r][c] == 10) ? NB_CYAN : NB_DARKGRAY);
    spr.fillRect(mmX + (int)posY, mmY + (int)posX, 2, 2, NB_YELLOW);
    for (int i = 0; i < MAX_BOTS; i++) if (bots[i].floor == currentFloor) spr.fillRect(mmX + (int)bots[i].y, mmY + (int)bots[i].x, 2, 2, NB_RED);

    spr.fillRect(0, vH, tftWidth, 12, NB_BLACK); spr.setTextSize(1); spr.setTextColor(NB_WHITE, NB_BLACK); spr.setCursor(3, vH + 2); spr.printf("T%d %ds", currentFloor + 1, surviveSec);
    spr.setCursor(54, vH + 2);
    if (inSafeZone) { spr.setTextColor(NB_GREEN, NB_BLACK); spr.print("[SAFE ROOM]"); }
    else if (blackout) { spr.setTextColor(NB_RED, NB_BLACK); spr.printf("DIEN:%d/3", fixedBoxes); }
    else if (bhopCombo > 0) { spr.setTextColor(NB_YELLOW, NB_BLACK); spr.printf("BHOP x%d", bhopCombo); }
    else { spr.setTextColor(flashlightOn ? NB_CYAN : NB_GRAY, NB_BLACK); spr.print(flashlightOn ? "DEN:BAT" : "DEN:TAT"); }
    if (escHoldProg > 0) { int bw = tftWidth - 40; spr.fillRect(18, 20, bw + 4, 16, NB_BLACK); spr.drawRect(18, 20, bw + 4, 16, NB_RED); spr.fillRect(20, 22, (bw * escHoldProg) / 100, 12, NB_RED); }
    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
}

void nextbot_setup() {
    if (!sprReady) { spr.setColorDepth(16); spr.createSprite(tftWidth, tftHeight); sprReady = true; }
    loadBotImagesFromSD(); nbState = NB_START; spr.fillSprite(NB_BLACK); spr.fillRect(8, 6, tftWidth - 16, 20, NB_RED);
    spr.setTextSize(1); spr.setTextColor(NB_WHITE, NB_RED); spr.setCursor(tftWidth / 2 - 48, 12); spr.print("NICO'S NEXTBOTS 3D");
    spr.setTextColor(NB_WHITE, NB_BLACK);
    spr.setCursor(8, 34); spr.print("- OK: Chay | Trai/Phai: Quay"); spr.setCursor(8, 46); spr.print("- Tren: Nhay | Duoi: Den/Tuong tac");
    spr.setCursor(8, 58); spr.print("- Mat dien: Sua du 3/3 hop dien"); spr.setCursor(8, 70); spr.print("- Doc Xanh (Cyan): Len/Xuong Tang");
    spr.setTextColor(NB_GREEN, NB_BLACK); spr.setCursor(8, tftHeight - 14); spr.print("Bam OK de bat dau!");
    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer()); nextbot_loop();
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
        if (nbState == NB_START || nbState == NB_OVER) { if (check(SelPress)) { nbSfx("jump", 900, 40); resetNb(); } delay(1); continue; }
        surviveSec = (now - startTime) / 1000;
        if (!blackout && now >= nextBlackoutTime) {
            blackout = true; fixedBoxes = 0;
            worldMap[0][6][11] = worldMap[0][16][6] = worldMap[1][4][15] = 8; // 2 hop o Tang 1, 1 hop o Tang 2// Ca 3 hop dien deu hong (mau do)
            nbSfx("alert", 160, 250);
        }

        bool dn = nbDown();
        if (dn) {
            if (lookObj == 8 && blackout && lookMX >= 0) {
                repairProg = min(100, repairProg + 3);
                if (repairProg >= 100) {
                    worldMap[currentFloor][lookMX][lookMY] = 9; // Danh dau hop dien nay da sua xong (mau xanh)// Danh dau hop dien nay da sua xong (mau xanh)
                    fixedBoxes++; repairProg = 0; nbSfx("jump", 900 + fixedBoxes * 150, 80);
                    if (fixedBoxes >= 3) { blackout = false; nextBlackoutTime = now + 45000; } // Sua du 3/3 hop moi sang den!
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
            uint8_t cx = worldMap[currentFloor][(int)nx][(int)posY];
            uint8_t cy = worldMap[currentFloor][(int)posX][(int)ny];
            if (cx == 0 || cx == 4 || cx == 7 || cx == 10) posX = nx;
            if (cy == 0 || cy == 4 || cy == 7 || cy == 10) posY = ny;
        }

        // ---> DÁN CODE BƯỚC 2 VÀO NGAY TẠI ĐÂY <---
        int pr = (int)posX, pc = (int)posY;
        if (pr >= 24 && pr <= 28 && pc >= 14 && pc <= 17) {
            playerZ = constrain((posX - 24.0f) / 4.0f, 0.0f, 1.0f);
            currentFloor = (playerZ >= 0.5f) ? 1 : 0;
        } else {
            playerZ = (currentFloor == 1) ? 1.0f : 0.0f;
        }

        inSafeZone = (worldMap[currentFloor][(int)posX][(int)posY] == 4);


        float nearD = 99.0f;
        for (int i = 0; i < MAX_BOTS; i++) {
            // Bot tu dong chuyen tang theo nguoi choi sau 3 giay neu khac tang
            if (bots[i].floor != currentFloor && (surviveSec % 6 == 0)) bots[i].floor = currentFloor;
            if (bots[i].floor != currentFloor) continue;
            float dx = posX - bots[i].x, dy = posY - bots[i].y, d = sqrtf(dx * dx + dy * dy); if (d < nearD) nearD = d;
            float bSpd = bots[i].speed + min(0.045f, surviveSec * 0.0005f);
            if (d > 0.05f) {
                int bestDir = -1; float bestScore = inSafeZone ? -9999.0f : 9999.0f;
                for (int k = 0; k < 8; k++) {
                    float nx = bots[i].x + dir8X[k] * bSpd, ny = bots[i].y + dir8Y[k] * bSpd;
                    if (worldMap[currentFloor][(int)nx][(int)ny] == 0) {
                        float nd = sqrtf((posX - nx) * (posX - nx) + (posY - ny) * (posY - ny));
                        if ((!inSafeZone && nd < bestScore) || (inSafeZone && nd > bestScore)) { bestScore = nd; bestDir = k; }
                    }
                }
                if (bestDir != -1) { bots[i].x += dir8X[bestDir] * bSpd; bots[i].y += dir8Y[bestDir] * bSpd; }
            }
            if (d < 0.48f && !inSafeZone) {
                nbState = NB_OVER; nbSfx("jumpscare", 180, 350); spr.fillSprite(NB_DARKRED); drawBot(bots[i].type, tftWidth / 2 - 36, 8, 72, 72, 0.1f);
                spr.setTextColor(NB_WHITE, NB_DARKRED); spr.setCursor(tftWidth / 2 - 42, tftHeight - 28); spr.print("BAN DA BI BAT!");
                spr.setTextColor(NB_YELLOW, NB_DARKRED); spr.setCursor(tftWidth / 2 - 48, tftHeight - 16); spr.printf("SONG SOT: %d GIAY", surviveSec);
                tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer()); break;
            }
        }
        if (nbState == NB_PLAY && nearD < 4.8f && !inSafeZone && (now - lastBeep > (unsigned long)(nearD * 150))) { lastBeep = now; nbSfx("alert", 320, 20); }
        if (nbState == NB_PLAY) render3D();
        delay(1);
    }
}
