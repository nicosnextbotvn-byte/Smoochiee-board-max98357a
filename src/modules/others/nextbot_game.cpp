#include "nextbot_game.h"
#include "core/display.h"
#include "core/mykeyboard.h"
#include "modules/others/audio.h"
#include <SD.h>
#include <globals.h>
#include <math.h>

#define NB_BLACK      0x0000
#define NB_WHITE      0xFFFF
#define NB_RED        0xF800
#define NB_DARKRED    0x5800
#define NB_GREEN      0x07E0
#define NB_DARKGREEN  0x0320
#define NB_BLUE       0x0295
#define NB_YELLOW     0xFFE0
#define NB_ORANGE     0xFD20
#define NB_GRAY       0x4208
#define NB_DARKGRAY   0x2104
#define NB_FLOOR      0x18E3
#define NB_CEIL       0x1082

#define MAP_SIZE 16
#define MAX_BOTS 3

// 0:Đường đi, 1:Tường xanh, 2:Tường vàng, 3:Cột trụ, 4:Cửa Safe Zone
static const uint8_t worldMap[MAP_SIZE][MAP_SIZE] = {
    {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},
    {1,4,0,0,0,0,1,0,0,0,0,0,0,0,0,1},
    {1,0,0,0,0,0,4,0,0,3,0,0,3,0,0,1},
    {1,0,0,2,2,0,1,0,0,0,0,0,0,0,0,1},
    {1,0,0,2,2,0,1,1,0,1,1,1,0,1,1,1},
    {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
    {1,1,0,1,1,0,3,0,0,3,0,0,2,2,0,1},
    {1,0,0,0,0,0,0,0,0,0,0,0,2,2,0,1},
    {1,0,0,3,0,0,2,2,0,2,2,0,0,0,0,1},
    {1,0,0,0,0,0,2,0,0,0,2,0,0,3,0,1},
    {1,1,1,0,1,1,2,0,4,0,2,0,0,0,0,1},
    {1,0,0,0,0,0,0,0,0,0,0,0,1,4,1,1},
    {1,0,0,2,2,0,0,3,0,0,3,0,1,0,0,1},
    {1,0,0,2,2,0,0,0,0,0,0,0,0,0,0,1},
    {1,0,0,0,0,0,1,0,0,0,0,0,0,0,4,1},
    {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1}
};

struct Nextbot { float x, y; int type; float speed; bool active; };
enum NbState { NB_START, NB_PLAY, NB_PAUSE, NB_OVER };

static TFT_eSPI nbHost = TFT_eSPI();
static TFT_eSprite spr = TFT_eSprite(&nbHost);
static bool sprReady = false;

static NbState nbState = NB_START;
static float posX = 2.5f, posY = 2.5f, dirX = 1.0f, dirY = 0.0f, planeX = 0.0f, planeY = 0.66f;
static float jumpZ = 0.0f, jumpVel = 0.0f;
static int bhopCombo = 0;
static unsigned long landTime = 0, startTime = 0, pauseStart = 0, totalPaused = 0;
static int surviveSec = 0, escHoldProg = 0;
static bool inSafeZone = false;
static Nextbot bots[MAX_BOTS];
static float zBuffer[320];

static bool nbLeftHeld() {
    if (check(PrevPress)) return true;
    #if defined(PREV_BTN)
    if (PREV_BTN >= 0 && digitalRead(PREV_BTN) == LOW) return true;
    #endif
    return (digitalRead(39) == LOW);
}
static bool nbRightHeld() {
    if (check(NextPress)) return true;
    #if defined(NEXT_BTN)
    if (NEXT_BTN >= 0 && digitalRead(NEXT_BTN) == LOW) return true;
    #endif
    return (digitalRead(38) == LOW);
}
static bool nbUpPressed() {
    if (check(UpPress)) return true;
    #if defined(UP_BTN)
    if (UP_BTN >= 0 && digitalRead(UP_BTN) == LOW) return true;
    #endif
    return (digitalRead(41) == LOW);
}
static bool nbDownPressed() {
    if (check(DownPress)) return true;
    #if defined(DOWN_BTN)
    if (DOWN_BTN >= 0 && digitalRead(DOWN_BTN) == LOW) return true;
    #endif
    return (digitalRead(40) == LOW);
}
static bool nbOkHeld() {
    if (check(SelPress)) return true;
    #if defined(SEL_BTN)
    if (SEL_BTN >= 0 && digitalRead(SEL_BTN) == LOW) return true;
    #endif
    return (digitalRead(0) == LOW);
}
static bool nbEscHeld() {
    #if defined(ESC_BTN)
    if (ESC_BTN > 0 && digitalRead(ESC_BTN) == LOW) return true;
    #endif
    #if defined(BACK_BTN)
    if (BACK_BTN > 0 && digitalRead(BACK_BTN) == LOW) return true;
    #endif
    return false;
}

static void nbSfx(const char* name, unsigned int freq, unsigned long dur) {
    if (!bruceConfig.soundEnabled) return;
    String mp3 = "/nextbot_sfx/" + String(name) + ".mp3";
    String wav = "/nextbot_sfx/" + String(name) + ".wav";
    if (SD.exists(mp3)) { stopAudioPlayback(); playAudioFile(&SD, mp3, PLAYBACK_ASYNC); return; }
    if (SD.exists(wav)) { stopAudioPlayback(); playAudioFile(&SD, wav, PLAYBACK_ASYNC); return; }
    if (freq > 0) _tone(freq, dur, PLAYBACK_ASYNC);
}

static uint16_t shadeColor(uint16_t col, float dist, bool darkSide) {
    float factor = 1.0f / (1.0f + dist * dist * 0.08f);
    if (darkSide) factor *= 0.72f;
    factor = constrain(factor, 0.08f, 1.0f);
    uint8_t r = ((col >> 11) & 0x1F) * factor;
    uint8_t g = ((col >> 5) & 0x3F) * factor;
    uint8_t b = (col & 0x1F) * factor;
    return (r << 11) | (g << 5) | b;
}

static void drawNextbotSprite(int type, int x0, int y0, int w, int h) {
    if (w < 2 || h < 2) return;
    if (type == 0) {
        spr.fillRect(x0, y0, w, h, 0x2104); spr.drawRect(x0, y0, w, h, NB_DARKRED);
        int ew = max(2, w / 4), eh = max(2, h / 5);
        spr.fillRect(x0 + w / 5, y0 + h / 4, ew, eh, NB_WHITE);
        spr.fillRect(x0 + w - w / 5 - ew, y0 + h / 4, ew, eh, NB_WHITE);
        spr.fillRect(x0 + w / 4, y0 + (h * 2) / 3, w / 2, max(2, h / 6), NB_BLACK);
    } else if (type == 1) {
        spr.fillRect(x0, y0, w, h, NB_DARKRED); spr.drawRect(x0, y0, w, h, NB_RED);
        int ew = max(2, w / 4), eh = max(2, h / 6);
        spr.fillRect(x0 + w / 5, y0 + h / 3, ew, eh, NB_YELLOW);
        spr.fillRect(x0 + w - w / 5 - ew, y0 + h / 3, ew, eh, NB_YELLOW);
        spr.fillRect(x0 + w / 5, y0 + (h * 2) / 3, (w * 3) / 5, max(2, h / 5), NB_WHITE);
    } else {
        spr.fillRect(x0, y0, w, h, NB_BLUE); spr.drawRect(x0, y0, w, h, NB_YELLOW);
        spr.fillRect(x0 + w / 4, y0 + h / 4, w / 2, max(2, h / 5), NB_WHITE);
        spr.fillRect(x0 + w / 4, y0 + (h * 3) / 5, w / 2, max(2, h / 6), NB_ORANGE);
    }
}

static void resetNextbotGame() {
    nbState = NB_PLAY;
    posX = 2.5f; posY = 2.5f; dirX = 1.0f; dirY = 0.0f; planeX = 0.0f; planeY = 0.66f;
    jumpZ = 0.0f; jumpVel = 0.0f; bhopCombo = 0;
    startTime = millis(); totalPaused = 0; surviveSec = 0; inSafeZone = false;
    bots[0] = {13.5f, 13.5f, 0, 0.042f, true};
    bots[1] = {13.5f, 2.5f,  1, 0.048f, true};
    bots[2] = {2.5f,  13.5f, 2, 0.055f, true};
}

static void renderNextbot3D() {
    int viewH = tftHeight - 12;
    int pitchOffset = (int)(jumpZ * 26.0f);
    int horizon = constrain(viewH / 2 + pitchOffset, 0, viewH);
    spr.fillRect(0, 0, tftWidth, horizon, NB_CEIL);
    spr.fillRect(0, horizon, tftWidth, viewH - horizon, NB_FLOOR);

    for (int x = 0; x < tftWidth; x++) {
        float cameraX = 2.0f * x / (float)tftWidth - 1.0f;
        float rayDirX = dirX + planeX * cameraX, rayDirY = dirY + planeY * cameraX;
        int mapX = (int)posX, mapY = (int)posY;
        float deltaDistX = (rayDirX == 0) ? 1e30f : fabs(1.0f / rayDirX);
        float deltaDistY = (rayDirY == 0) ? 1e30f : fabs(1.0f / rayDirY);
        float sideDistX, sideDistY;
        int stepX, stepY;

        if (rayDirX < 0) { stepX = -1; sideDistX = (posX - mapX) * deltaDistX; }
        else { stepX = 1; sideDistX = (mapX + 1.0f - posX) * deltaDistX; }
        if (rayDirY < 0) { stepY = -1; sideDistY = (posY - mapY) * deltaDistY; }
        else { stepY = 1; sideDistY = (mapY + 1.0f - posY) * deltaDistY; }

        int hit = 0, side = 0;
        while (hit == 0) {
            if (sideDistX < sideDistY) { sideDistX += deltaDistX; mapX += stepX; side = 0; }
            else { sideDistY += deltaDistY; mapY += stepY; side = 1; }
            if (mapX < 0 || mapX >= MAP_SIZE || mapY < 0 || mapY >= MAP_SIZE) { hit = 1; break; }
            if (worldMap[mapX][mapY] > 0) hit = worldMap[mapX][mapY];
        }

        float perpWallDist = max(0.1f, (side == 0) ? (sideDistX - deltaDistX) : (sideDistY - deltaDistY));
        zBuffer[x] = perpWallDist;
        int lineHeight = (int)(viewH / perpWallDist);
        int drawStart = max(0, -lineHeight / 2 + viewH / 2 + pitchOffset);
        int drawEnd = min(viewH - 1, lineHeight / 2 + viewH / 2 + pitchOffset);

        uint16_t baseCol = (hit == 2) ? NB_YELLOW : (hit == 3) ? NB_GRAY : (hit == 4) ? NB_GREEN : NB_BLUE;
        if (drawEnd > drawStart) spr.drawFastVLine(x, drawStart, drawEnd - drawStart, shadeColor(baseCol, perpWallDist, side == 1));
    }

    int order[MAX_BOTS] = {0, 1, 2};
    float distSq[MAX_BOTS];
    for (int i = 0; i < MAX_BOTS; i++) distSq[i] = (posX - bots[i].x) * (posX - bots[i].x) + (posY - bots[i].y) * (posY - bots[i].y);
    for (int i = 0; i < MAX_BOTS - 1; i++) {
        for (int j = i + 1; j < MAX_BOTS; j++) {
            if (distSq[order[i]] < distSq[order[j]]) { int t = order[i]; order[i] = order[j]; order[j] = t; }
        }
    }
    float minBotDist = 99.0f;
    for (int i = 0; i < MAX_BOTS; i++) {
        int idx = order[i];
        if (!bots[idx].active) continue;
        float d = sqrtf(distSq[idx]);
        if (d < minBotDist) minBotDist = d;

        float spriteX = bots[idx].x - posX, spriteY = bots[idx].y - posY;
        float invDet = 1.0f / (planeX * dirY - dirX * planeY);
        float transformX = invDet * (dirY * spriteX - dirX * spriteY);
        float transformY = invDet * (-planeY * spriteX + planeX * spriteY);

        if (transformY > 0.15f) {
            int spriteScreenX = (int)((tftWidth / 2) * (1 + transformX / transformY));
            int spriteHeight = abs((int)(viewH / transformY));
            int drawStartY = -spriteHeight / 2 + viewH / 2 + pitchOffset;
            int drawStartX = -spriteHeight / 2 + spriteScreenX;
            int checkCol = constrain(spriteScreenX, 0, tftWidth - 1);
            if (transformY < zBuffer[checkCol]) {
                int drawH = min(viewH - drawStartY, spriteHeight);
                if (drawH > 0) drawNextbotSprite(bots[idx].type, drawStartX, max(0, drawStartY), spriteHeight, drawH);
            }
        }
    }

    if (minBotDist < 3.5f && !inSafeZone && (millis() / 120) % 2 == 0) {
        spr.drawRect(0, 0, tftWidth, viewH, NB_RED);
    }

    int mmSize = 32, mmX = tftWidth - mmSize - 3, mmY = 3;
    spr.fillRect(mmX - 1, mmY - 1, mmSize + 2, mmSize + 2, NB_BLACK);
    spr.drawRect(mmX - 1, mmY - 1, mmSize + 2, mmSize + 2, NB_GRAY);
    for (int r = 0; r < MAP_SIZE; r++) {
        for (int c = 0; c < MAP_SIZE; c++) {
            if (worldMap[r][c] > 0) spr.fillRect(mmX + c * 2, mmY + r * 2, 2, 2, (worldMap[r][c] == 4) ? NB_GREEN : NB_DARKGRAY);
        }
    }
    spr.fillRect(mmX + (int)posY * 2, mmY + (int)posX * 2, 2, 2, NB_YELLOW);
    for (int i = 0; i < MAX_BOTS; i++) if (bots[i].active) spr.fillRect(mmX + (int)bots[i].y * 2, mmY + (int)bots[i].x * 2, 2, 2, NB_RED);

    spr.fillRect(0, viewH, tftWidth, 12, NB_BLACK);
    spr.setTextSize(1); spr.setTextColor(NB_WHITE, NB_BLACK);
    spr.setCursor(3, viewH + 2); spr.printf("TIME:%ds", surviveSec);

    if (inSafeZone) { spr.setTextColor(NB_GREEN, NB_BLACK); spr.setCursor(62, viewH + 2); spr.print("[SAFE ZONE]"); }
    else if (bhopCombo > 0) { spr.setTextColor(NB_YELLOW, NB_BLACK); spr.setCursor(62, viewH + 2); spr.printf("BHOP x%d!", bhopCombo); }
    else { spr.setTextColor(minBotDist < 4.0f ? NB_RED : NB_GRAY, NB_BLACK); spr.setCursor(62, viewH + 2); spr.printf("BOT:%.1fm", minBotDist); }

    if (escHoldProg > 0) {
        int bw = tftWidth - 40;
        spr.fillRect(18, 20, bw + 4, 16, NB_BLACK); spr.drawRect(18, 20, bw + 4, 16, NB_RED);
        spr.fillRect(20, 22, (bw * escHoldProg) / 100, 12, NB_RED);
        spr.setTextColor(NB_WHITE); spr.setCursor(26, 24); spr.printf("GIU ESC 3s THOAT (%d%%)", escHoldProg);
    }
    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
}

void nextbot_setup() {
    if (!sprReady) { spr.setColorDepth(16); spr.createSprite(tftWidth, tftHeight); sprReady = true; }
    nbState = NB_START;
    spr.fillSprite(NB_BLACK);
    spr.fillRect(8, 6, tftWidth - 16, 20, NB_RED);
    spr.setTextSize(1); spr.setTextColor(NB_WHITE, NB_RED);
    spr.setCursor(tftWidth / 2 - 48, 12); spr.print("NICO'S NEXTBOTS 3D");
    spr.setTextColor(NB_YELLOW, NB_BLACK); spr.setCursor(8, 32); spr.print("DIEU KHIEN:");
    spr.setTextColor(NB_WHITE, NB_BLACK);
    spr.setCursor(8, 44); spr.print("- Giu OK: Di thang");
    spr.setCursor(8, 56); spr.print("- Trai / Phai: Quay ngang nhanh");
    spr.setCursor(8, 68); spr.print("- Nut Tren: Nhay (B-Hop tang toc)");
    spr.setCursor(8, 80); spr.print("- Nut Duoi: Tam dung (Pause)");
    spr.setTextColor(NB_GREEN, NB_BLACK); spr.setCursor(8, tftHeight - 14); spr.print("Bam OK de bat dau chay!");
    tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
    nextbot_loop();
}

void nextbot_loop() {
    static unsigned long escStart = 0, lastEsc = 0, lastWarnBeep = 0;
    static bool escHolding = false, upLock = false, downLock = false;

    while (true) {
        unsigned long now = millis();
        bool escEv = check(EscPress) || nbEscHeld();
        if (escEv) { if (!escHolding) { escHolding = true; escStart = now; } lastEsc = now; }
        if (escHolding) {
            if (!nbEscHeld() && (now - lastEsc > 250)) { escHolding = false; escHoldProg = 0; }
            else {
                unsigned long held = now - escStart;
                escHoldProg = min(100, (int)((held * 100) / 3000));
                if (held >= 3000) { escHolding = false; escHoldProg = 0; stopAudioPlayback(); returnToMenu = true; break; }
            }
        }

        if (nbState == NB_START || nbState == NB_OVER) {
            if (check(SelPress)) { nbSfx("jump", 900, 40); resetNextbotGame(); }
            delay(15); continue;
        }

        bool downNow = nbDownPressed();
        if (downNow && !downLock) {
            downLock = true;
            if (nbState == NB_PLAY) {
                nbState = NB_PAUSE; pauseStart = now;
                spr.fillRect(24, tftHeight / 2 - 22, tftWidth - 48, 44, NB_BLACK);
                spr.drawRect(24, tftHeight / 2 - 22, tftWidth - 48, 44, NB_YELLOW);
                spr.setTextSize(1); spr.setTextColor(NB_YELLOW, NB_BLACK);
                spr.setCursor(tftWidth / 2 - 30, tftHeight / 2 - 12); spr.print("TAM DUNG");
                spr.setTextColor(NB_WHITE, NB_BLACK);
                spr.setCursor(32, tftHeight / 2 + 4); spr.print("Nut Duoi/OK: Choi tiep");
                tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
            } else if (nbState == NB_PAUSE) { totalPaused += (now - pauseStart); nbState = NB_PLAY; }
        } else if (!downNow) downLock = false;

        if (nbState == NB_PAUSE) {
            if (check(SelPress)) { totalPaused += (now - pauseStart); nbState = NB_PLAY; }
            delay(15); continue;
        }

        surviveSec = (now - startTime - totalPaused) / 1000;
        float rotSpeed = 0.135f;
        if (nbLeftHeld()) {
            float odx = dirX, opx = planeX;
            dirX = dirX * cosf(rotSpeed) - dirY * sinf(rotSpeed);
            dirY = odx * sinf(rotSpeed) + dirY * cosf(rotSpeed);
            planeX = planeX * cosf(rotSpeed) - planeY * sinf(rotSpeed);
            planeY = opx * sinf(rotSpeed) + planeY * cosf(rotSpeed);
        }
        if (nbRightHeld()) {
            float odx = dirX, opx = planeX;
            dirX = dirX * cosf(-rotSpeed) - dirY * sinf(-rotSpeed);
            dirY = odx * sinf(-rotSpeed) + dirY * cosf(-rotSpeed);
            planeX = planeX * cosf(-rotSpeed) - planeY * sinf(-rotSpeed);
            planeY = opx * sinf(-rotSpeed) + planeY * cosf(-rotSpeed);
        }

        bool upNow = nbUpPressed();
        if (upNow && !upLock && jumpZ == 0.0f) {
            upLock = true; jumpVel = 0.14f;
            bhopCombo = (now - landTime < 380) ? min(5, bhopCombo + 1) : 1;
            nbSfx("jump", 600 + bhopCombo * 120, 25);
        } else if (!upNow) upLock = false;

        if (jumpZ > 0.0f || jumpVel != 0.0f) {
            jumpZ += jumpVel; jumpVel -= 0.018f;
            if (jumpZ <= 0.0f) { jumpZ = 0.0f; jumpVel = 0.0f; landTime = now; }
        } else if (now - landTime > 420) bhopCombo = 0;

        float moveSpeed = 0.085f + (bhopCombo * 0.022f);
        if (nbOkHeld()) {
            float nx = posX + dirX * moveSpeed, ny = posY + dirY * moveSpeed;
            uint8_t cx = worldMap[(int)nx][(int)posY], cy = worldMap[(int)posX][(int)ny];
            if (cx == 0 || cx == 4) posX = nx;
            if (cy == 0 || cy == 4) posY = ny;
        }

        inSafeZone = (worldMap[(int)posX][(int)posY] == 4);
        float nearest = 99.0f;
        for (int i = 0; i < MAX_BOTS; i++) {
            if (!bots[i].active) continue;
            float dx = posX - bots[i].x, dy = posY - bots[i].y;
            float dist = sqrtf(dx * dx + dy * dy);
            if (dist < nearest) nearest = dist;
            float spd = bots[i].speed + min(0.025f, surviveSec * 0.0003f);
            if (inSafeZone) { dx = -dx; dy = -dy; }
            if (dist > 0.05f) {
                float vx = (dx / dist) * spd, vy = (dy / dist) * spd;
                if (worldMap[(int)(bots[i].x + vx)][(int)bots[i].y] == 0) bots[i].x += vx;
                if (worldMap[(int)bots[i].x][(int)(bots[i].y + vy)] == 0) bots[i].y += vy;
            }
            if (dist < 0.45f && !inSafeZone) {
                nbState = NB_OVER; nbSfx("jumpscare", 180, 350);
                spr.fillSprite(NB_DARKRED);
                drawNextbotSprite(bots[i].type, tftWidth / 2 - 36, 8, 72, 72);
                spr.setTextSize(1); spr.setTextColor(NB_WHITE, NB_DARKRED);
                spr.setCursor(tftWidth / 2 - 42, tftHeight - 28); spr.print("BAN DA BI BAT!");
                spr.setTextColor(NB_YELLOW, NB_DARKRED);
                spr.setCursor(tftWidth / 2 - 48, tftHeight - 16); spr.printf("SONG SOT: %d GIAY", surviveSec);
                tft.pushImage(0, 0, tftWidth, tftHeight, (uint16_t*)spr.getPointer());
                break;
            }
        }
        if (nbState == NB_PLAY && nearest < 4.5f && !inSafeZone && (now - lastWarnBeep > (unsigned long)(nearest * 150))) {
            lastWarnBeep = now; nbSfx("alert", 320, 20);
        }
        if (nbState == NB_PLAY) renderNextbot3D();
        delay(16);
    }
}
