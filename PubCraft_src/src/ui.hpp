#pragma once
#include "common.hpp"
#include "player.hpp"
#include "world.hpp"
#include "network.hpp"
#include "gl_renderer.hpp"

enum class Screen { MainMenu, Singleplayer, CreateWorld, Settings, InGame, Pause, Inventory, Crafting, Furnace, Chest, Chat, Multiplayer, MultiplayerHost, MultiplayerJoin, Death, Achievements };

struct Settings {
    int renderDistance = 6;
    bool fullscreen = false;
    float mouseSensitivity = 0.12f;
    float volume = 0.7f;
    bool fancyLeaves = true;
    bool showFps = true;
};

struct Achievement { std::string id; std::string title; bool unlocked=false; };

class UI {
public:
    Screen screen = Screen::MainMenu;
    Settings settings;
    std::string chatInput;
    std::vector<std::string> chatLines;
    std::string statusLine;
    std::vector<Achievement> achievements;
    bool showDebug=false;
    float fps=60.0f;
    bool hosting=false; // mirrors Network host state, used by the pause menu
    bool mining=false;           // true while a block is being broken
    float mineProgress=0.0f;     // 0..1, drives the crack overlay/progress bar
    float damageFlash=0.0f;      // red vignette when a mob hurts the player

    // Workstations: a real 3x3 crafting grid, a 2x2 inventory grid, and a furnace.
    bool craftingAtTable=false;
    std::array<ItemStack,9> craftGrid{};
    ItemStack craftResult;
    ItemStack cursor;
    std::array<ItemStack,3> furnaceSlots{}; // input, fuel, output
    std::array<ItemStack,9> chestSlots{};   // currently open chest
    IVec3 chestPos{0,0,0};
    bool chestOpen=false;
    float furnaceBurn=0.0f, furnaceBurnMax=0.0f, furnaceCook=0.0f;
    std::string workstationMsg; float workstationMsgTimer=0.0f;

    // world creation
    std::string newWorldName = "New World";
    std::string newWorldSeed = "";
    bool generatingWorld = false;
    int genDone = 0;
    int genTotal = 0;

    // multiplayer inputs
    std::string mpRoom = "pubcraft";
    std::string mpHost = "pubcraft.gt.tc";
    std::string mpPort = "7777";
    std::string mpSignal = "https://pubcraft.gt.tc/index.php";
    std::string mpName = "Player";
    std::vector<std::string> mpWorlds; DWORD mpWorldsTick = 0; int mpWorldIdx = 0; // saved worlds to host
    std::string mpAddr; // optional direct address "ip" or "ip:port" (skips the signal server)
    int mpFocus = 1; // multiplayer text field: 0 = player name, 1 = room code, 2 = address

    void init();
    void addChat(const std::string& s);
    void unlock(const std::string& id);

    void updateAndDraw(Renderer& r, World& world, Player& player, Network& net, float dt);
    bool capturesMouse() const;
    bool capturesKeyboard() const;

    // inventory/crafting helpers
    void openCrafting(bool atTable);
    void openFurnace();
    void openChest(World& world, int x, int y, int z);
    void closeWorkstation(Player& player, World& world);
    void tickFurnace(float dt);
    void drawHotbar(Renderer& r, Player& player, int screenW, int screenH);
    void drawInventoryScreen(Renderer& r, Player& player, int screenW, int screenH);
    void drawCraftingScreen(Renderer& r, Player& player, int screenW, int screenH);
    void drawFurnaceScreen(Renderer& r, Player& player, int screenW, int screenH);
    void drawChestScreen(Renderer& r, Player& player, int screenW, int screenH);
    void drawPauseMenu(Renderer& r, Player& player, int screenW, int screenH);
    void drawMainMenu(Renderer& r, int screenW, int screenH);
    void drawSettings(Renderer& r, int screenW, int screenH);
    void drawCreateWorld(Renderer& r, int screenW, int screenH);
    void drawMultiplayer(Renderer& r, Network& net, int screenW, int screenH);

    void handleChar(const std::string& chars);
    void handleKey(int vk, bool pressed, World& world, Player& player, Network& net);

private:
    void clickSlot(ItemStack& slot, bool right);
    void returnWorkstationItems(Player* player);
    void drawButton(Renderer& r, float x,float y,float w,float h, const std::string& label, bool hover=false);
    bool button(Renderer& r, float x,float y,float w,float h, const std::string& label);
    bool mouseOver(float x,float y,float w,float h) const;
    bool buttonColored(Renderer& r, float x,float y,float w,float h, const std::string& label, float cr,float cg,float cb, bool enabled=true);
    int mx=0,my=0; bool mclick=false; bool mdown=false;
    float craftMsgTimer=0; std::string craftMsg;
};
