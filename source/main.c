#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "pikachu.h"

#if __has_include(<fat.h>)
#include <fat.h>
#define HAS_FAT 1
#else
#define HAS_FAT 0
#endif

#define SAVE_MAGIC   0x504B4944u /* "PKID" */
#define SAVE_VERSION 1u
#define SAVE_PATH    "/pokemon_idle.sav"

typedef struct {
    u32 magic;
    u32 version;
    u32 money;
    u32 stage;
    u32 killsInStage;
    u32 atkLv;
    u32 buddyLv;
    u32 dexCount;
    u32 totalTaps;
    u32 lastTimestamp;
} SaveData;

typedef struct {
    const char* name;
    const char* art[4];
} WildMon;

static const WildMon WILD_TABLE[] = {
    { "RATTATA", {
        "  /\\_/\\  ",
        " ( o.o ) ",
        "  > ^ <  ",
        "  ~(_)_  "
    }},
    { "PIDGEY", {
        "   ___   ",
        "  (o> )  ",
        " //_\\ \\  ",
        "   \" \"   "
    }},
    { "CATERPIE", {
        "  o  o   ",
        " (o..o)  ",
        "  \\__/-- ",
        "  oooo~  "
    }},
    { "EEVEE", {
        "  /\\ /\\  ",
        " ( ^.^ ) ",
        "  /###\\  ",
        "  (___)~ "
    }},
    { "CHARMANDER", {
        "   /\\    ",
        "  (o_o) *",
        "  /|_\\ / ",
        "   / \\   "
    }},
    { "SNORLAX", {
        "  /\\_/\\  ",
        " ( -_- ) ",
        " /     \\ ",
        " (_____) "
    }},
    { "DRAGONITE", {
        "  \\___/  ",
        " ( o_o ) ",
        " /|===|\\ ",
        "  /   \\  "
    }},
    { "MEWTWO", {
        "  |\\_/|  ",
        " ( >_< ) ",
        "  /| |\\  ",
        "  /   \\~ "
    }}
};

#define WILD_COUNT (sizeof(WILD_TABLE) / sizeof(WILD_TABLE[0]))

static SaveData gSave;
static bool gFatReady = false;

static u32 gEnemyMaxHp = 20;
static u32 gEnemyHp = 20;
static u32 gEnemyIdx = 0;

static char gLogMsg[32] = "Welcome to Pokemon Idle DS!";
static char gOfflineMsg[32] = "";
static u32 gFrameCount = 0;
static u32 gHitFlash = 0;
static bool gDirty = true;

static u32 getTapDamage(void) {
    u32 base = 2 + gSave.atkLv * 3;
    u32 bonus = (base * (gSave.dexCount * 15)) / 100;
    return base + bonus;
}

static u32 getAutoDps(void) {
    u32 base = 1 + gSave.buddyLv * 4;
    u32 bonus = (base * (gSave.dexCount * 15)) / 100;
    return base + bonus;
}

static u32 getAtkCost(void) {
    return 15 + gSave.atkLv * 18 + (gSave.atkLv * gSave.atkLv * 2);
}

static u32 getBuddyCost(void) {
    return 25 + gSave.buddyLv * 25 + (gSave.buddyLv * gSave.buddyLv * 3);
}

static u32 getBallCost(void) {
    return 60 + gSave.dexCount * 85;
}

static const char* getPartnerName(void) {
    if (gSave.atkLv >= 20) return "RAICHU";
    if (gSave.atkLv >= 8)  return "PIKACHU";
    return "PICHU";
}

static void spawnWild(void) {
    gEnemyIdx = (gSave.stage - 1) % WILD_COUNT;
    gEnemyMaxHp = 20 + (gSave.stage - 1) * 18 + (gSave.stage * gSave.stage * 2);
    gEnemyHp = gEnemyMaxHp;
}

static void initDefaultSave(void) {
    memset(&gSave, 0, sizeof(gSave));
    gSave.magic = SAVE_MAGIC;
    gSave.version = SAVE_VERSION;
    gSave.money = 0;
    gSave.stage = 1;
    gSave.killsInStage = 0;
    gSave.atkLv = 1;
    gSave.buddyLv = 1;
    gSave.dexCount = 1;
    gSave.totalTaps = 0;
    gSave.lastTimestamp = (u32)time(NULL);
}

static bool saveGame(bool silent) {
    if (!gFatReady) {
        if (!silent) {
            snprintf(gLogMsg, sizeof(gLogMsg), "No SD/FAT: RAM mode only");
        }
        return false;
    }
    gSave.lastTimestamp = (u32)time(NULL);
    FILE* f = fopen(SAVE_PATH, "wb");
    if (!f) {
        if (!silent) {
            snprintf(gLogMsg, sizeof(gLogMsg), "Save failed!");
        }
        return false;
    }
    fwrite(&gSave, sizeof(SaveData), 1, f);
    fclose(f);
    if (!silent) {
        snprintf(gLogMsg, sizeof(gLogMsg), "Saved to SD card!");
    }
    return true;
}

static void loadGame(void) {
    initDefaultSave();
    if (!gFatReady) return;

    FILE* f = fopen(SAVE_PATH, "rb");
    if (!f) return;

    SaveData temp;
    size_t readCount = fread(&temp, sizeof(SaveData), 1, f);
    fclose(f);

    if (readCount == 1 && temp.magic == SAVE_MAGIC && temp.version == SAVE_VERSION) {
        gSave = temp;
        if (gSave.stage == 0) gSave.stage = 1;
        if (gSave.atkLv == 0) gSave.atkLv = 1;
        if (gSave.buddyLv == 0) gSave.buddyLv = 1;

        u32 now = (u32)time(NULL);
        if (now > gSave.lastTimestamp) {
            u32 elapsed = now - gSave.lastTimestamp;
            if (elapsed > 86400u) elapsed = 86400u; /* cap at 24h */
            if (elapsed >= 10u) {
                u32 reward = (elapsed * getAutoDps()) / 2u;
                if (reward < 5u) reward = 5u;
                gSave.money += reward;
                snprintf(gOfflineMsg, sizeof(gOfflineMsg), "OFFLINE +%luP (%lus)",
                         (unsigned long)reward, (unsigned long)elapsed);
            }
        }
        snprintf(gLogMsg, sizeof(gLogMsg), "Loaded save from SD!");
    }
}

static void dealDamage(u32 dmg) {
    if (dmg >= gEnemyHp) {
        u32 reward = 10 + gSave.stage * 7;
        gSave.money += reward;
        gSave.killsInStage++;
        if (gSave.killsInStage >= 5) {
            gSave.killsInStage = 0;
            gSave.stage++;
            snprintf(gLogMsg, sizeof(gLogMsg), "STAGE %lu CLEAR! +%luP",
                     (unsigned long)(gSave.stage - 1), (unsigned long)reward);
        } else {
            snprintf(gLogMsg, sizeof(gLogMsg), "Defeated %s! +%luP",
                     WILD_TABLE[gEnemyIdx].name, (unsigned long)reward);
        }
        spawnWild();
    } else {
        gEnemyHp -= dmg;
    }
    gDirty = true;
}

static void drawHpBar(char* out, u32 hp, u32 maxHp, int width) {
    int filled = 0;
    if (maxHp > 0) {
        filled = (int)((hp * (u32)width) / maxHp);
        if (hp > 0 && filled == 0) filled = 1;
        if (filled > width) filled = width;
    }
    out[0] = '[';
    for (int i = 0; i < width; i++) {
        out[i + 1] = (i < filled) ? '#' : '-';
    }
    out[width + 1] = ']';
    out[width + 2] = '\0';
}

static void renderTop(PrintConsole* top) {
    consoleSelect(top);
    iprintf("\x1b[0;0H");

    iprintf("\x1b[33m== POKEMON IDLE DS (DEMO) ==\x1b[39m   \n");
    iprintf("STAGE: %-3lu (%lu/5)  DEX: %-3lu   \n",
            (unsigned long)gSave.stage,
            (unsigned long)gSave.killsInStage,
            (unsigned long)gSave.dexCount);
    iprintf("MONEY: \x1b[32m%-10lu P\x1b[39m           \n", (unsigned long)gSave.money);
    iprintf("------------------------------\n");

    const WildMon* w = &WILD_TABLE[gEnemyIdx];
    iprintf("WILD: %-12s            \n", w->name);
    for (int i = 0; i < 8; i++) {
    for (int i = 0; i < 4; i++) {
    iprintf("                              \n");
    }

    char bar[24];
    drawHpBar(bar, gEnemyHp, gEnemyMaxHp, 18);
    iprintf("HP: %s\n", bar);
    iprintf("    %-6lu / %-6lu           \n",
            (unsigned long)gEnemyHp, (unsigned long)gEnemyMaxHp);

    iprintf("------------------------------\n");
    iprintf("PARTNER: %-8s (Lv.%-3lu)   \n",
            getPartnerName(), (unsigned long)gSave.atkLv);
    iprintf("TAP DMG: %-6lu AUTO: %-5lu/s \n",
            (unsigned long)getTapDamage(), (unsigned long)getAutoDps());
    iprintf("DEX BONUS: +%lu%% ALL DMG      \n",
            (unsigned long)(gSave.dexCount * 15));
    iprintf("------------------------------\n");

    if (gOfflineMsg[0] != '\0') {
        iprintf("\x1b[33m%-30s\x1b[39m\n", gOfflineMsg);
    } else {
        time_t now = time(NULL);
        struct tm* t = localtime(&now);
        if (t) {
            iprintf("RTC: %04d-%02d-%02d %02d:%02d:%02d     \n",
                    t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
                    t->tm_hour, t->tm_min, t->tm_sec);
        } else {
            iprintf("RTC: ACTIVE                   \n");
        }
    }
    iprintf("\x1b[32m> %-28s\x1b[39m\n", gLogMsg);
}

static void renderBottom(PrintConsole* bottom) {
    consoleSelect(bottom);
    iprintf("\x1b[0;0H");

    iprintf("\x1b[36m  [ TOUCH SCREEN CONTROLS ]   \x1b[39m\n\n");

    /* Button 1: rows 2..7, cols 1..30 */
    iprintf(" +----------------------------+\n");
    iprintf(" |                            |\n");
    iprintf(" |   \x1b[33mTAP TO ATTACK! (or A)\x1b[39m    |\n");
    iprintf(" |       DMG: %-6lu          |\n", (unsigned long)getTapDamage());
    iprintf(" |                            |\n");
    iprintf(" +----------------------------+\n\n");

    /* Row 2 Buttons: rows 9..14 */
    u32 atkCost = getAtkCost();
    u32 budCost = getBuddyCost();
    const char* c1 = (gSave.money >= atkCost) ? "\x1b[32m" : "\x1b[37m";
    const char* c2 = (gSave.money >= budCost) ? "\x1b[32m" : "\x1b[37m";

    iprintf(" +------------+ +------------+\n");
    iprintf(" |%s LV UP (X)  \x1b[39m| |%s AUTO (Y)   \x1b[39m|\n", c1, c2);
    iprintf(" | Lv.%-3lu     | | Lv.%-3lu     |\n",
            (unsigned long)gSave.atkLv, (unsigned long)gSave.buddyLv);
    iprintf(" | %-6luP    | | %-6luP    |\n",
            (unsigned long)atkCost, (unsigned long)budCost);
    iprintf(" +------------+ +------------+\n\n");

    /* Row 3 Buttons: rows 16..20 */
    u32 ballCost = getBallCost();
    const char* c3 = (gSave.money >= ballCost) ? "\x1b[32m" : "\x1b[37m";

    iprintf(" +------------+ +------------+\n");
    iprintf(" |%s CATCH (B)  \x1b[39m| | \x1b[36mSAVE (ST)\x1b[39m  |\n", c3);
    iprintf(" | +15%% DMG   | | Write SD   |\n");
    iprintf(" | %-6luP    | | %-10s |\n",
            (unsigned long)ballCost, gFatReady ? "SD: OK" : "RAM ONLY");
    iprintf(" +------------+ +------------+\n\n");

    iprintf(" Total Taps: %-10lu       ", (unsigned long)gSave.totalTaps);
}

static void actionAttack(void) {
    gSave.totalTaps++;
    gHitFlash = 6;
    dealDamage(getTapDamage());
}

static void actionUpgradeAtk(void) {
    u32 cost = getAtkCost();
    if (gSave.money >= cost) {
        gSave.money -= cost;
        gSave.atkLv++;
        snprintf(gLogMsg, sizeof(gLogMsg), "Partner Lv.%lu!", (unsigned long)gSave.atkLv);
    } else {
        snprintf(gLogMsg, sizeof(gLogMsg), "Need %luP for Lv Up!", (unsigned long)cost);
    }
    gDirty = true;
}

static void actionUpgradeBuddy(void) {
    u32 cost = getBuddyCost();
    if (gSave.money >= cost) {
        gSave.money -= cost;
        gSave.buddyLv++;
        snprintf(gLogMsg, sizeof(gLogMsg), "Auto DPS Lv.%lu!", (unsigned long)gSave.buddyLv);
    } else {
        snprintf(gLogMsg, sizeof(gLogMsg), "Need %luP for Auto!", (unsigned long)cost);
    }
    gDirty = true;
}

static void actionCatch(void) {
    u32 cost = getBallCost();
    if (gSave.money >= cost) {
        gSave.money -= cost;
        gSave.dexCount++;
        snprintf(gLogMsg, sizeof(gLogMsg), "Caught %s! Dex:%lu",
                 WILD_TABLE[gEnemyIdx].name, (unsigned long)gSave.dexCount);
    } else {
        snprintf(gLogMsg, sizeof(gLogMsg), "Need %luP for Ball!", (unsigned long)cost);
    }
    gDirty = true;
}

int main(void) {
    videoSetMode(MODE_0_2D);
    videoSetModeSub(MODE_0_2D);

    vramSetBankA(VRAM_A_MAIN_BG);
    vramSetBankC(VRAM_C_SUB_BG);
    vramSetBankB(VRAM_B_MAIN_SPRITE);
    oamInit(&oamMain, SpriteMapping_1D_128, false);
    dmaCopy(pikachuPal, SPRITE_PALETTE, pikachuPalLen);

    u16* monGfx = oamAllocateGfx(&oamMain, SpriteSize_64x64, SpriteColorFormat_256Color);
    dmaCopy(pikachuTiles, monGfx, pikachuTilesLen);

    PrintConsole topScreen;
    PrintConsole bottomScreen;

    consoleInit(&topScreen, 3, BgType_Text4bpp, BgSize_T_256x256, 31, 0, true, true);
    consoleInit(&bottomScreen, 3, BgType_Text4bpp, BgSize_T_256x256, 31, 0, false, true);

#if HAS_FAT
    gFatReady = fatInitDefault();
#else
    gFatReady = false;
#endif

    loadGame();
    spawnWild();

    renderTop(&topScreen);
    renderBottom(&bottomScreen);

    while (pmMainLoop()) {
        swiWaitForVBlank();
        int spriteX = (gHitFlash > 0) ? 98 : 96;
        oamSet(&oamMain, 0, spriteX, 40, 0, 0,
               SpriteSize_64x64, SpriteColorFormat_256Color,
               monGfx, -1, false, false, false, false, false);
        oamUpdate(&oamMain);
        gFrameCount++;

        if (gHitFlash > 0) {
            gHitFlash--;
            if (gHitFlash == 0) gDirty = true;
        }

        /* Auto-attack once per second (60 VBlanks) */
        if (gFrameCount % 60 == 0) {
            dealDamage(getAutoDps());
            gDirty = true;
        }

        /* Auto-save every 30 seconds */
        if (gFatReady && (gFrameCount % 1800 == 0)) {
            saveGame(true);
        }

        scanKeys();
        u32 down = keysDown();

        if (down & KEY_A)     actionAttack();
        if (down & KEY_X)     actionUpgradeAtk();
        if (down & KEY_Y)     actionUpgradeBuddy();
        if (down & KEY_B)     actionCatch();
        if (down & KEY_START) { saveGame(false); gDirty = true; }

        if (down & KEY_TOUCH) {
            touchPosition touch;
            touchRead(&touch);
            if (touch.px > 0 || touch.py > 0) {
                int col = touch.px / 8;
                int row = touch.py / 8;

                if (row >= 2 && row <= 7 && col >= 1 && col <= 30) {
                    actionAttack();
                } else if (row >= 9 && row <= 13) {
                    if (col >= 1 && col <= 14) {
                        actionUpgradeAtk();
                    } else if (col >= 16 && col <= 29) {
                        actionUpgradeBuddy();
                    }
                } else if (row >= 15 && row <= 19) {
                    if (col >= 1 && col <= 14) {
                        actionCatch();
                    } else if (col >= 16 && col <= 29) {
                        saveGame(false);
                        gDirty = true;
                    }
                }
            }
        }

        if (gDirty) {
            renderTop(&topScreen);
            renderBottom(&bottomScreen);
            gDirty = false;
        }
    }

    saveGame(true);
    return 0;
}
