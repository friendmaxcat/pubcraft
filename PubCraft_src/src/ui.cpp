#include "ui.hpp"
#include "platform.hpp"
#include "save.hpp"
#include "crafting.hpp"

void UI::init(){
    achievements.clear();
    achievements.push_back({"open_inventory","Open inventory",false});
    achievements.push_back({"first_craft","First craft",false});
    achievements.push_back({"build_shelter","Build a shelter",false});
    achievements.push_back({"enter_nether","Enter the Nether",false});
    achievements.push_back({"enter_end","Enter the End",false});
}

void UI::addChat(const std::string& s){
    chatLines.push_back(s);
    if(chatLines.size()>100) chatLines.erase(chatLines.begin());
}
void UI::unlock(const std::string& id){
    for(auto &a: achievements){ if(a.id==id && !a.unlocked){ a.unlocked=true; addChat("[Achievement] " + a.title); } }
}

bool UI::capturesMouse() const {
    return screen==Screen::MainMenu || screen==Screen::CreateWorld || screen==Screen::Settings || screen==Screen::Pause || screen==Screen::Inventory || screen==Screen::Crafting || screen==Screen::Furnace || screen==Screen::Chest || screen==Screen::Multiplayer || screen==Screen::MultiplayerHost || screen==Screen::MultiplayerJoin || screen==Screen::Death || screen==Screen::Achievements || screen==Screen::Singleplayer;
}
bool UI::capturesKeyboard() const {
    return screen==Screen::Chat || screen==Screen::CreateWorld || screen==Screen::Multiplayer || screen==Screen::MultiplayerHost || screen==Screen::MultiplayerJoin;
}

bool UI::mouseOver(float x,float y,float w,float h) const {
    return mx>=x && mx<=x+w && my>=y && my<=y+h;
}

// A click is only "fresh" for the single frame in which WM_LBUTTONDOWN arrived.
// pollEvents() clears mousePressed every frame, so buttons could be missed when a
// click happened between two frames (fast clicking, or a frame stalled by network
// work such as the relay handshake). Accepting mouseButtons[0] too would make
// every button auto-repeat while the mouse is held down, so instead we remember
// the pressed edge here and consume it on the first button that takes it.
static bool g_uiClickConsumed = false;
static bool uiClicked(UI* self){
    bool fresh = g_platform.input.mousePressed[0];
    if(fresh) g_uiClickConsumed = false;
    if(g_uiClickConsumed) return false;
    if(fresh || self->mclick){ g_uiClickConsumed = true; return true; }
    return false;
}

void UI::drawButton(Renderer& r, float x,float y,float w,float h, const std::string& label, bool hover){
    if(hover) r.drawRect(x,y,w,h, 0.35f,0.45f,0.55f,0.95f);
    else r.drawRect(x,y,w,h, 0.18f,0.20f,0.24f,0.92f);
    r.drawRect(x,y,w,2, 1,1,1,0.08f);
    r.drawRect(x,y+h-2,w,2, 0,0,0,0.25f);
    float tw = (float)label.size()*12.0f;
    r.drawText(x + (w-tw)*0.5f, y + (h-18)*0.5f, label, 240,240,240,255, 2.0f);
}

bool UI::button(Renderer& r, float x,float y,float w,float h, const std::string& label){
    bool hov = mouseOver(x,y,w,h);
    drawButton(r,x,y,w,h,label,hov);
    return hov && uiClicked(this);
}

void UI::openCrafting(bool atTable){
    returnWorkstationItems(nullptr);
    craftGrid = {};
    craftResult = {};
    cursor = {};
    craftingAtTable = atTable;
    chestOpen = false;
    workstationMsg.clear(); workstationMsgTimer=0;
    screen = Screen::Crafting;
}

void UI::openFurnace(){
    returnWorkstationItems(nullptr);
    furnaceSlots = {};
    furnaceBurn = furnaceBurnMax = furnaceCook = 0.0f;
    cursor = {};
    chestOpen = false;
    workstationMsg.clear(); workstationMsgTimer=0;
    screen = Screen::Furnace;
}

void UI::openChest(World& world, int x,int y,int z){
    chestPos = {x,y,z};
    chestSlots = world.chestSlots(x,y,z);
    chestOpen = true;
    cursor = {};
    workstationMsg.clear(); workstationMsgTimer=0;
    screen = Screen::Chest;
}

void UI::returnWorkstationItems(Player* player){
    if(!player){
        // Called before replacing the grid: nothing to return yet.
        return;
    }
    for(auto &s : craftGrid){ if(s.id!=I_NONE && s.count>0) player->inv.add(s); }
    for(auto &s : furnaceSlots){ if(s.id!=I_NONE && s.count>0) player->inv.add(s); }
    if(cursor.id!=I_NONE && cursor.count>0) player->inv.add(cursor);
    craftGrid = {}; furnaceSlots = {}; craftResult = {}; cursor = {};
}

void UI::closeWorkstation(Player& player, World& world){
    if(chestOpen){
        world.chestSlots(chestPos.x,chestPos.y,chestPos.z) = chestSlots;
        chestOpen = false;
    }
    returnWorkstationItems(&player);
}

void UI::clickSlot(ItemStack& slot, bool right){
    int maxStack = itemInfo(cursor.id).maxStack;
    if(maxStack<1) maxStack=64;
    if(cursor.id==I_NONE || cursor.count<=0){
        if(slot.id==I_NONE || slot.count<=0) return;
        int take = right ? (slot.count+1)/2 : slot.count;
        cursor = slot; cursor.count=(u8)take;
        slot.count -= (u8)take;
        if(slot.count<=0){ slot.id=I_NONE; slot.dmg=0; }
        return;
    }
    if(slot.id==I_NONE || slot.count<=0 || slot.id==cursor.id){
        int space = (slot.id==cursor.id) ? maxStack-slot.count : maxStack;
        int put = right ? 1 : std::min(space, (int)cursor.count);
        if(put<=0) return;
        if(slot.id==I_NONE){ slot.id=cursor.id; slot.dmg=cursor.dmg; slot.count=0; }
        slot.count += (u8)put;
        cursor.count -= (u8)put;
        if(cursor.count<=0){ cursor.id=I_NONE; cursor.dmg=0; }
        return;
    }
    if(!right) std::swap(cursor, slot);
}

void UI::tickFurnace(float dt){
    ItemStack& input = furnaceSlots[0];
    ItemStack& fuel  = furnaceSlots[1];
    ItemStack& output= furnaceSlots[2];
    u16 resultId=I_NONE; u8 resultCount=0;
    bool canSmelt = input.id!=I_NONE && input.count>0 && crafting::smeltResult(input.id,resultId,resultCount) &&
                    (output.id==I_NONE || (output.id==resultId && output.count<itemInfo(resultId).maxStack));

    if(furnaceBurn<=0 && fuel.id!=I_NONE && fuel.count>0 && canSmelt){
        float secs = crafting::fuelSeconds(fuel.id);
        if(secs>0){
            furnaceBurn = furnaceBurnMax = secs;
            fuel.count--; if(fuel.count<=0){ fuel.id=I_NONE; fuel.dmg=0; }
        }
    }
    if(furnaceBurn>0){
        furnaceBurn = std::max(0.0f, furnaceBurn-dt);
        if(canSmelt && input.count>0){
            furnaceCook += dt;
            if(furnaceCook>=5.0f){
                furnaceCook=0;
                input.count--; if(input.count<=0){ input.id=I_NONE; input.dmg=0; }
                if(output.id==I_NONE){ output.id=resultId; output.dmg=0; output.count=0; }
                output.count = (u8)std::min((int)itemInfo(resultId).maxStack, (int)output.count+resultCount);
            }
        } else furnaceCook=0;
    } else furnaceCook=0;
}

// First-person arm/hand swing. swingTime is set to 0 on each click and then
// advanced by main.cpp; the sweep lasts ~0.35s like a Minecraft arm swing.
static void drawHeldHand(Renderer& r, Player& player, int W, int H){
    float t = fmodf(player.swingTime, 0.35f)/0.35f;
    float angle = -55.0f*sinf(t*PI);
    float lift = 26.0f*sinf(t*PI);
    float pivotX = (float)W - 92.0f, pivotY = (float)H - 36.0f;

    glPushMatrix();
    glTranslatef(pivotX, pivotY, 0);
    glRotatef(angle, 0, 0, 1);
    glTranslatef(-pivotX, -pivotY, 0);
    u16 held = player.inv.hotbar(player.inv.selected).id;
    if(held==I_NONE || player.inv.hotbar(player.inv.selected).count<=0){
        r.drawRect((float)W-122, (float)H-118-lift, 68, 96, 0.82f,0.60f,0.42f,1.0f);
        r.drawRect((float)W-122, (float)H-118-lift, 68, 12, 0.65f,0.44f,0.30f,1.0f);
    } else {
        r.drawItemIcon(held, (float)W-126, (float)H-126-lift, 92);
    }
    glPopMatrix();
}

void UI::drawHotbar(Renderer& r, Player& player, int screenW, int screenH){
    int slots=9; float slotSize=44; float pad=4;
    float total = slots*slotSize + (slots-1)*pad;
    float x0 = (screenW-total)*0.5f;
    float y0 = screenH - slotSize - 16;
    r.drawRect(x0-8, y0-8, total+16, slotSize+16, 0,0,0,0.35f);
    for(int i=0;i<9;i++){
        float x=x0 + i*(slotSize+pad);
        float y=y0;
        bool sel = (player.inv.selected==i);
        r.drawRect(x,y,slotSize,slotSize, sel?0.9f:0.2f, sel?0.9f:0.2f, sel?0.9f:0.25f, sel?0.35f:0.55f);
        ItemStack& s = player.inv.slots[i];
        if(s.id!=I_NONE && s.count>0){
            r.drawItemIcon(s.id, x+6,y+6, slotSize-12);
            if(s.count>1) r.drawText(x+slotSize-18,y+slotSize-18, std::to_string(s.count), 255,255,255,255, 1.8f);
        }
        r.drawText(x+4,y+2, std::to_string(i+1), 200,200,200,180, 1.2f);
    }
    // HP / Hunger
    r.drawText(x0, y0-28, "HP: " + std::to_string(player.hp) + "/20", 255,100,100,255, 2.0f);
    r.drawText(x0+180, y0-28, "Hunger: " + std::to_string(player.hunger) + "/20", 255,200,100,255, 2.0f);
}

void UI::drawMainMenu(Renderer& r, int W,int H){
    r.drawRect(0,0,(float)W,(float)H, 0.08f,0.12f,0.10f,1.0f);
    r.drawText(W*0.5f - 170, 90, "PubCraft", 120,255,140,255, 6.0f);
    r.drawText(W*0.5f - 160, 150, "A tiny voxel sandbox (C++/OpenGL)", 220,230,220,220, 1.8f);
    float bw=360,bh=44,x=W*0.5f-bw*0.5f, y=240;
    if(button(r,x,y,bw,bh,"Singleplayer")) screen=Screen::Singleplayer;
    if(button(r,x,y+60,bw,bh,"Create World")) screen=Screen::CreateWorld;
    if(button(r,x,y+120,bw,bh,"Multiplayer")) screen=Screen::Multiplayer;
    if(button(r,x,y+180,bw,bh,"Settings")) screen=Screen::Settings;
    if(button(r,x,y+240,bw,bh,"Quit")) PostQuitMessage(0);
    r.drawText(20, (float)H-30, "Textures: ./textures  |  Mods: ./mods  |  Server plugins: ./plugins", 180,180,180,200, 1.6f);
}

void UI::drawSettings(Renderer& r, int W,int H){
    r.drawRect(0,0,(float)W,(float)H,0.05f,0.07f,0.09f,0.96f);
    r.drawText(W*0.5f-90, 80, "Settings", 240,240,240,255, 4.0f);
    float x=W*0.5f-260, y=180;
    if(button(r,x,y,520,40,"Render distance: " + std::to_string(settings.renderDistance) + " chunks")) { settings.renderDistance++; if(settings.renderDistance>10) settings.renderDistance=3; }
    if(button(r,x,y+55,520,40, std::string("Show FPS: ") + (settings.showFps?"ON":"OFF"))) settings.showFps=!settings.showFps;
    if(button(r,x,y+110,520,40, std::string("Fancy leaves: ") + (settings.fancyLeaves?"ON":"OFF"))) settings.fancyLeaves=!settings.fancyLeaves;
    if(button(r,x,y+165,520,40, "Volume: " + std::to_string((int)(settings.volume*100)) + "% (click to change)")){ settings.volume += 0.1f; if(settings.volume>1.001f) settings.volume=0.0f; }
    if(button(r,x,y+220,520,40, std::string("Fullscreen: ") + (settings.fullscreen?"ON":"OFF") + "  (F11)")){
        g_platform.toggleFullscreen();
        settings.fullscreen = g_platform.fullscreen;
    }
    if(button(r,x,y+285,520,44,"Back")) screen=Screen::MainMenu;
}

static bool isValidNameChar(char c){ return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c==' '; }

void UI::handleChar(const std::string& chars){
    if(screen==Screen::Chat){
        for(char c: chars){ if(c=='\b'){ if(!chatInput.empty()) chatInput.pop_back(); } else if((unsigned char)c>=32 && chatInput.size()<120) chatInput.push_back(c); }
    } else if(screen==Screen::CreateWorld){
        if(generatingWorld) return;
        for(char c: chars){ if(c=='\b'){ if(!newWorldName.empty()) newWorldName.pop_back(); } else if(isValidNameChar(c) && newWorldName.size()<32) newWorldName.push_back(c); }
    } else if(screen==Screen::Multiplayer || screen==Screen::MultiplayerJoin || screen==Screen::MultiplayerHost){
        std::string& t = (mpFocus==0) ? mpName : (mpFocus==1 ? mpRoom : mpAddr);
        size_t maxLen = (mpFocus==0) ? 16 : (mpFocus==1 ? 32 : 64);
        for(char c: chars){
            if(c=='\b'){ if(!t.empty()) t.pop_back(); }
            else if(t.size()<maxLen){
                bool ok = (mpFocus==0) ? isValidNameChar(c)
                        : (mpFocus==1) ? (isalnum((unsigned char)c) || c=='_' || c=='-')
                                       : (isalnum((unsigned char)c) || c=='.' || c==':' || c=='-');
                if(ok) t.push_back(c);
            }
        }
    }
}

void UI::handleKey(int vk, bool pressed, World& world, Player& player, Network& net){
    if(!pressed) return;
    if(screen==Screen::Chat){
        if(vk==VK_ESCAPE){ screen=Screen::InGame; chatInput.clear(); g_platform.setMouseCapture(true); }
        else if(vk==VK_RETURN){
            if(!chatInput.empty()){
                if(chatInput[0]=='/'){
                    auto cmd = chatInput;
                    std::stringstream ss(cmd); std::string c; ss>>c;
                    // /sethome is the one command every player may use; all
                    // other commands (including /home) are admin-only.  On a
                    // multiplayer client the admin is the host, never a guest.
                    bool admin = (net.mode != NetMode::Client);
                    if(c!="/sethome" && !admin){
                        addChat("Only the server admin can use " + c + ".");
                    } else {
                        addChat(cmd);
                        if(c=="/help"){ addChat("Commands: /sethome (all players) | admin only: /home /time day|night /weather clear|rain /give <id> [n] /tp x y z /gamemode /seed"); }
                        else if(c=="/sethome"){ player.home = {(int)floorf(player.pos.x),(int)floorf(player.pos.y),(int)floorf(player.pos.z)}; player.hasHome=true; addChat("Home set."); unlock("build_shelter"); }
                        else if(c=="/home"){ if(player.hasHome) { player.pos={(float)player.home.x+0.5f,(float)player.home.y+1,(float)player.home.z+0.5f}; addChat("Teleported home."); } else addChat("Home is not set. Use /sethome"); }
                        else if(c=="/time"){ std::string v; ss>>v; if(v=="day") world.timeOfDay=0.25f; else if(v=="night") world.timeOfDay=0.75f; addChat("Time changed."); }
                        else if(c=="/weather"){ std::string v; ss>>v; if(v=="rain") {world.weatherRain=1; world.weatherTarget=1;} else {world.weatherRain=0; world.weatherTarget=0;} addChat("Weather changed."); }
                        else if(c=="/give"){ std::string id; int n=1; ss>>id>>n; u16 item= (u16)atoi(id.c_str()); if(item==0){ if(id=="diamond") item=I_DIAMOND; else if(id=="iron") item=I_IRON_INGOT; else if(id=="torch") item=I_TORCH; else if(id=="bread") item=I_BREAD; }
                            if(item>0){ player.inv.add({item,(u8)clampi(n,1,64),0}); addChat("Item given."); } else addChat("Usage: /give <id|diamond|iron|torch|bread> [n]"); }
                        else if(c=="/tp"){ float x,y,z; if(ss>>x>>y>>z){ player.pos={x,y,z}; addChat("Teleported."); } else addChat("Usage: /tp x y z"); }
                        else if(c=="/gamemode"){ player.flying=!player.flying; addChat(player.flying?"Fly mode: ON":"Fly mode: OFF"); }
                        else if(c=="/seed"){ addChat("Seed: " + std::to_string(world.seed)); }
                        else { addChat("Unknown command. /help"); }
                    }
                } else {
                    std::string msg = "<"+player.name+"> " + chatInput;
                    if(net.mode!=NetMode::None) net.sendChat(msg);
                    else addChat(msg);
                }
            }
            chatInput.clear(); screen=Screen::InGame; g_platform.setMouseCapture(true);
        }
        return;
    }

    if(screen==Screen::Multiplayer || screen==Screen::MultiplayerJoin || screen==Screen::MultiplayerHost){
        if(vk==VK_ESCAPE) screen=Screen::MainMenu;
        else if(vk==VK_TAB) mpFocus = (mpFocus+1)%3;
        return;
    }

    // global in-game keys
    if(vk==VK_ESCAPE){
        if(screen==Screen::InGame){ screen=Screen::Pause; g_platform.setMouseCapture(false); }
        else if(screen==Screen::Pause || screen==Screen::Inventory || screen==Screen::Crafting || screen==Screen::Furnace || screen==Screen::Chest || screen==Screen::Achievements || screen==Screen::Settings){
            if(screen==Screen::Crafting || screen==Screen::Furnace || screen==Screen::Chest) closeWorkstation(player,world);
            screen=Screen::InGame; g_platform.setMouseCapture(true);
        }
    }
    if(screen==Screen::Inventory && vk=='C'){ openCrafting(false); screen=Screen::Crafting; return; }
    if(screen!=Screen::InGame) return;

    if(vk=='E'){ screen=Screen::Inventory; g_platform.setMouseCapture(false); unlock("open_inventory"); }
    if(vk=='C'){ openCrafting(false); g_platform.setMouseCapture(false); }
    if(vk=='T' || vk==VK_OEM_2){ screen=Screen::Chat; g_platform.setMouseCapture(false); chatInput.clear(); if(vk==VK_OEM_2) chatInput="/"; }
    if(vk==VK_F5){ player.thirdPerson=!player.thirdPerson; }
    if(vk==VK_F3){ showDebug=!showDebug; }
    if(vk>='1' && vk<='9'){ player.inv.selected = vk-'1'; }
}

void UI::drawCreateWorld(Renderer& r, int W,int H){
    r.drawRect(0,0,(float)W,(float)H,0.05f,0.07f,0.09f,0.96f);
    r.drawText(W*0.5f-150, 80, "Create World", 240,240,240,255,4.0f);
    if(generatingWorld){
        float x=W*0.5f-260, y=260;
        r.drawText(x, y, "Generating terrain, please wait...", 230,230,230,255, 2.0f);
        r.drawRect(x, y+42, 520, 28, 0,0,0,0.55f);
        float frac = genTotal>0 ? (float)genDone/(float)genTotal : 0.0f;
        if(frac<0) frac=0;
        if(frac>1) frac=1;
        r.drawRect(x+2, y+44, 516*frac, 24, 0.25f,0.65f,0.35f,0.95f);
        r.drawText(x, y+86, std::to_string(genDone)+" / "+std::to_string(genTotal)+" chunks", 210,220,210,255, 2.0f);
        r.drawText(x, y+126, "World: " + newWorldName, 190,200,190,220, 1.8f);
        return;
    }
    float x=W*0.5f-260, y=200;
    r.drawText(x,y-30, "World name (type):", 220,220,220,255,2.0f);
    r.drawRect(x,y,520,44,0,0,0,0.35f);
    r.drawText(x+10,y+12, newWorldName + "_", 255,255,255,255,2.0f);
    if(button(r,x,y+70,520,44,"Create and Play")){
        if(newWorldName.empty()) newWorldName="NewWorld";
        std::string dir = "saves/" + newWorldName;
        fs::create_directories(dir);
        // actual creation handled in main by checking flag via statusLine
        statusLine = "CREATE_WORLD:" + newWorldName;
    }
    if(button(r,x,y+130,520,44,"Back")) screen=Screen::MainMenu;
}

static float tw(const std::string& s, float sc){ return (float)s.size()*6.0f*sc; }
static std::string fitText(const std::string& s, float maxW, float sc){
    size_t mc = (size_t)std::max(1.0f, maxW/(6.0f*sc));
    if(s.size()<=mc) return s;
    if(mc<=3) return s.substr(0,mc);
    return s.substr(0,mc-3)+"...";
}

bool UI::buttonColored(Renderer& r, float x,float y,float w,float h, const std::string& label, float cr,float cg,float cb, bool enabled){
    bool hov = enabled && mouseOver(x,y,w,h);
    float k = !enabled ? 0.45f : (hov ? 1.25f : 1.0f);
    r.drawRect(x,y,w,h, std::min(1.0f,cr*k), std::min(1.0f,cg*k), std::min(1.0f,cb*k), enabled?0.96f:0.6f);
    r.drawRect(x,y,w,2, 1,1,1,0.14f);
    r.drawRect(x,y+h-3,w,3, 0,0,0,0.30f);
    int a = enabled ? 255 : 130;
    r.drawText(x + (w-tw(label,2.0f))*0.5f, y + (h-18)*0.5f, label, 245,245,245,a, 2.0f);
    return hov && uiClicked(this);
}

void UI::drawMultiplayer(Renderer& r, Network& net, int W,int H){
    screen = Screen::Multiplayer; // Host/Join are merged into this one page
    const bool hostingNow = net.isHosting();
    const bool connectedNow = net.connected;

    // ---- background + header ----
    r.drawRect(0,0,(float)W,(float)H, 0.05f,0.07f,0.09f,1.0f);
    r.drawRect(0,0,(float)W,150, 0.08f,0.11f,0.14f,1.0f);
    r.drawRect(0,148,(float)W,2, 0.25f,0.65f,0.35f,0.85f);
    const std::string title = "Multiplayer";
    r.drawText(W*0.5f - tw(title,4.0f)*0.5f, 38, title, 240,240,240,255, 4.0f);
    const std::string sub = "Host a server from this PC or join a friend by room code";
    r.drawText(W*0.5f - tw(sub,1.8f)*0.5f, 100, sub, 160,185,165,235, 1.8f);

    float pw = std::min((float)W-60.0f, 940.0f);
    float px = ((float)W-pw)*0.5f;
    float y = 172;

    // ---- status bar ----
    {
        std::string st = net.status;
        std::string low = st; std::transform(low.begin(),low.end(),low.begin(),::tolower);
        bool bad = low.find("fail")!=std::string::npos || low.find("lost")!=std::string::npos || low.find("not found")!=std::string::npos
                || low.find("disconnected")!=std::string::npos || low.find("expired")!=std::string::npos || low.find("busy")!=std::string::npos;
        float dr=0.55f,dg=0.55f,db=0.58f; std::string tag="OFFLINE";
        if(hostingNow){ dr=0.30f; dg=0.85f; db=0.45f; tag="HOSTING"; }
        else if(connectedNow){ dr=0.30f; dg=0.85f; db=0.45f; tag="CONNECTED"; }
        else if(bad){ dr=0.90f; dg=0.35f; db=0.35f; tag="ERROR"; }
        r.drawRect(px,y,pw,42, 0.10f,0.13f,0.16f,0.95f);
        r.drawRect(px,y,4,42, dr,dg,db,1.0f);
        r.drawRect(px+18,y+15,12,12, dr,dg,db,1.0f);
        r.drawText(px+42, y+12, tag, (int)(dr*255),(int)(dg*255),(int)(db*255),255, 2.0f);
        float tx = px+42+tw(tag,2.0f)+20;
        if(st.empty()) st = hostingNow ? "Server is running" : "Not connected";
        r.drawText(tx, y+14, fitText(st, pw-(tx-px)-14, 1.8f), 215,215,200,235, 1.8f);
    }
    y += 58;

    // ---- player name / room code fields ----
    {
        float ch=104;
        r.drawRect(px,y,pw,ch, 0.10f,0.13f,0.16f,0.95f);
        float fw=(pw-80.0f)/3.0f;
        auto field=[&](float fx,const char* label,std::string& val,int idx){
            float fy=y+14;
            r.drawText(fx,fy,label,170,190,175,235,1.6f);
            float by=fy+24, bh=40;
            bool foc=(mpFocus==idx);
            if(mouseOver(fx,by,fw,bh) && uiClicked(this)) mpFocus=idx;
            r.drawRect(fx,by,fw,bh, 0,0,0,0.5f);
            float br=foc?0.25f:0.30f, bg=foc?0.70f:0.35f, bb=foc?0.38f:0.40f, ba=foc?1.0f:0.6f;
            r.drawRect(fx,by,fw,2,br,bg,bb,ba); r.drawRect(fx,by+bh-2,fw,2,br,bg,bb,ba);
            r.drawRect(fx,by,2,bh,br,bg,bb,ba); r.drawRect(fx+fw-2,by,2,bh,br,bg,bb,ba);
            std::string shown = fitText(val, fw-28, 2.0f);
            if(foc && (GetTickCount()/500)%2==0) shown += "_";
            r.drawText(fx+12, by+11, shown, 255,255,255,255, 2.0f);
        };
        field(px+20,          "Player name",            mpName, 0);
        field(px+40+fw,       "Room code",              mpRoom, 1);
        field(px+60+fw*2.0f,  "Address (optional, ip:port)", mpAddr, 2);
        y += ch + 16;
    }

    // ---- Host / Join cards ----
    float cw=(pw-16)*0.5f, chh=232;
    auto card=[&](float cx,const char* head,float hr,float hg,float hb){
        r.drawRect(cx,y,cw,chh, 0.10f,0.13f,0.16f,0.95f);
        r.drawRect(cx,y,cw,4, hr,hg,hb,1.0f);
        r.drawText(cx+20,y+22,head,240,240,240,255,2.6f);
    };

    // refresh the saved-worlds list every couple of seconds
    if(mpWorlds.empty() || GetTickCount()-mpWorldsTick > 2000){
        mpWorlds = SaveSystem::listWorlds("saves"); mpWorldsTick = GetTickCount();
        if(mpWorldIdx >= (int)mpWorlds.size()) mpWorldIdx = 0;
    }
    // Host
    {
        float cx=px;
        card(cx,"Host a server",0.25f,0.65f,0.35f);
        float ty=y+64;
        if(hostingNow){
            r.drawText(cx+20,ty,    "Server is running", 120,230,140,255,1.8f);
            r.drawText(cx+20,ty+30, fitText("Room:  "+mpRoom, cw-40,1.8f), 225,225,225,255,1.8f);
            r.drawText(cx+20,ty+56, "Port:  " + std::to_string(net.port), 225,225,225,255,1.8f);
            r.drawText(cx+20,ty+82, "Players online:  " + std::to_string(net.playerCount()), 225,225,225,255,1.8f);
        } else {
            r.drawText(cx+20,ty,    fitText("Pick a world, friends join with your", cw-40,1.7f), 190,200,190,235,1.7f);
            r.drawText(cx+20,ty+24, fitText("room code (port 7777).", cw-40,1.7f), 190,200,190,235,1.7f);
            if(mpWorlds.empty()){
                r.drawText(cx+20,ty+62, fitText("No worlds yet - create one first.", cw-40,1.7f), 230,190,110,235,1.7f);
            } else {
                std::string lbl = fitText("World: " + mpWorlds[mpWorldIdx], cw-64, 2.0f);
                if(button(r,cx+20,ty+54,cw-40,34,lbl)) mpWorldIdx = (mpWorldIdx+1) % (int)mpWorlds.size();
            }
        }
        float by=y+chh-66;
        if(hostingNow){
            if(buttonColored(r,cx+20,by,cw-40,46,"STOP SERVER",0.72f,0.26f,0.26f)){ net.hostStop(); }
        } else {
            bool canStart = !mpWorlds.empty() && !connectedNow;
            if(buttonColored(r,cx+20,by,cw-40,46,"START SERVER",0.22f,0.58f,0.32f,canStart)){
                if(mpRoom.empty()) mpRoom="pubcraft";
                statusLine = "HOST_WORLD:" + mpWorlds[mpWorldIdx];   // loads the world and starts the server
            }
        }
    }
    // Join
    {
        float cx=px+cw+16;
        card(cx,"Join a game",0.30f,0.50f,0.78f);
        float ty=y+64;
        r.drawText(cx+20,ty,    fitText("Finds the room on the signal server,", cw-40,1.7f), 190,200,210,235,1.7f);
        r.drawText(cx+20,ty+24, fitText("downloads the world and drops you in.", cw-40,1.7f), 190,200,210,235,1.7f);
        r.drawText(cx+20,ty+56, fitText(mpAddr.empty() ? ("Signal: " + mpSignal) : ("Direct: " + mpAddr), cw-40,1.5f), 140,155,170,220,1.5f);
        if(hostingNow) r.drawText(cx+20,ty+82, fitText("Stop your server to join another.", cw-40,1.5f), 230,190,110,235,1.5f);
        if(connectedNow && !net.worldAttached){
            // world download progress
            float bx=cx+20, bw=cw-40, byy=ty+84;
            float frac = net.joinChunkTotal>0 ? (float)net.joinChunkGot/(float)net.joinChunkTotal : (net.joinReady?1.0f:0.0f);
            if(frac<0) frac=0; if(frac>1) frac=1;
            r.drawRect(bx,byy,bw,16, 0,0,0,0.55f);
            r.drawRect(bx+2,byy+2,(bw-4)*frac,12, 0.30f,0.55f,0.85f,0.95f);
        }
        float by=y+chh-66;
        if(connectedNow){
            if(buttonColored(r,cx+20,by,cw-40,46,"DISCONNECT",0.72f,0.26f,0.26f)){ net.disconnect(); net.status="Disconnected"; }
        } else {
            if(buttonColored(r,cx+20,by,cw-40,46,"JOIN ROOM",0.26f,0.44f,0.72f,!hostingNow)){
                if(mpRoom.empty()) mpRoom="pubcraft";
                if(mpName.empty()) mpName="Player";
                std::string host,port="7777",err;
                bool ok=false;
                if(!mpAddr.empty()){
                    // direct connection (same PC, LAN or a known IP): no signal server needed
                    host = mpAddr;
                    size_t c = host.rfind(':');
                    if(c!=std::string::npos && host.find(':')==c){ port = host.substr(c+1); host.resize(c); }
                    if(host.empty()) host = "127.0.0.1";
                    ok = net.connectTo(host,(u16)atoi(port.c_str()), mpName);
                } else {
                    net.status = "Connecting through relay...";
                    ok = net.joinViaRelay(mpSignal, mpRoom, mpName);
                }
                (void)ok;
            }
        }
    }
    y += chh + 18;

    // ---- footer ----
    float fy = std::max(y, (float)H-68.0f);
    if(button(r,px,fy,200,44,"Back")) screen=Screen::MainMenu;
    const std::string hint = "Tab - next field    Esc - back";
    r.drawText(px+pw-tw(hint,1.5f), fy+14, hint, 140,155,145,220, 1.5f);
}

void UI::drawPauseMenu(Renderer& r, Player& /*player*/, int W,int H){
    r.drawRect(0,0,(float)W,(float)H,0,0,0,0.45f);
    r.drawText(W*0.5f-70,120,"Paused",255,255,255,255,4.0f);
    float x=W*0.5f-200,y=220;
    if(button(r,x,y,400,44,"Resume")) { screen=Screen::InGame; g_platform.setMouseCapture(true); }
    if(button(r,x,y+60,400,44,"Achievements")) { screen=Screen::Achievements; }
    if(button(r,x,y+120,400,44,"Save World")) { statusLine = "SAVE_WORLD"; }
    if(button(r,x,y+180,400,44,"Settings")) { screen=Screen::Settings; }
    if(button(r,x,y+240,400,44,"Quit to Menu")) { statusLine = "EXIT_TO_MENU"; }
    if(button(r,x,y+300,400,44, hosting ? "Stop server" : "Start server")) { statusLine = "HOST_TOGGLE"; }
}

static void drawSlot(Renderer& r, float x,float y,float s, const ItemStack& it, bool hover){
    r.drawRect(x,y,s,s, hover?0.45f:0.18f, hover?0.45f:0.18f, hover?0.45f:0.18f, 0.9f);
    r.drawRect(x,y,s,1,1,1,1,0.08f); r.drawRect(x,y+s-1,s,1,0,0,0,0.25f);
    if(it.id!=I_NONE && it.count>0){
        r.drawItemIcon(it.id, x+4,y+4,s-8);
        if(it.count>1) r.drawText(x+s-18,y+s-18,std::to_string(it.count),255,255,255,255,1.6f);
    }
}

void UI::drawInventoryScreen(Renderer& r, Player& player, int W,int H){
    r.drawRect(0,0,(float)W,(float)H,0,0,0,0.45f);
    r.drawText(W*0.5f-100,60,"Inventory",255,255,255,255,4.0f);
    float s=44,p=6; float gridW=9*s+8*p; float x0=W*0.5f-gridW*0.5f; float y0=140;
    // main 27
    for(int row=0; row<3; row++){
        for(int col=0; col<9; col++){
            int idx = 9 + row*9 + col;
            float x=x0+col*(s+p), y=y0+row*(s+p);
            bool hov=mouseOver(x,y,s,s);
            drawSlot(r,x,y,s,player.inv.slots[idx],hov);
            if(hov && (uiClicked(this) || g_platform.input.mousePressed[1])) clickSlot(player.inv.slots[idx], g_platform.input.mousePressed[1]);
        }
    }
    // hotbar
    float y1 = y0 + 3*(s+p) + 18;
    for(int col=0; col<9; col++){
        float x=x0+col*(s+p), y=y1;
        bool hov=mouseOver(x,y,s,s);
        drawSlot(r,x,y,s,player.inv.slots[col],hov);
        if(hov && (uiClicked(this) || g_platform.input.mousePressed[1])){
            if(uiClicked(this) && cursor.id==I_NONE) player.inv.selected=col;
            else clickSlot(player.inv.slots[col], g_platform.input.mousePressed[1]);
        }
    }
    r.drawText(x0, y1+60, "LMB: pick up / place stack    RMB: pick up / place one.", 220,220,220,220,1.6f);
    r.drawText(x0, y1+85, "Press C for crafting, E/Esc to close.", 220,220,220,220,1.6f);
}

void UI::drawCraftingScreen(Renderer& r, Player& player, int W,int H){
    r.drawRect(0,0,(float)W,(float)H,0,0,0,0.72f);
    r.drawText(W*0.5f-110,46, craftingAtTable?"Crafting Table":"Crafting",255,255,255,255,4.0f);

    const int dim = craftingAtTable ? 3 : 2;
    const float s=48, p=4;
    float gx = W*0.5f - (dim*s+(dim-1)*p)*0.5f - 60;
    float gy = 110;
    for(int row=0; row<dim; row++) for(int col=0; col<dim; col++){
        int idx = row*3+col;
        float x=gx+col*(s+p), y=gy+row*(s+p);
        bool hov=mouseOver(x,y,s,s);
        drawSlot(r,x,y,s,craftGrid[idx],hov);
        if(hov && (uiClicked(this) || g_platform.input.mousePressed[1])) clickSlot(craftGrid[idx], g_platform.input.mousePressed[1]);
    }
    r.drawRect(gx+dim*(s+p)+18, gy, 52, 52, 0.16f,0.18f,0.20f,0.95f);
    r.drawText(gx-10, gy-28, "Grid", 210,220,210,230,1.8f);
    r.drawText(gx+dim*(s+p)+14, gy-28, "Result", 210,220,210,230,1.8f);

    crafting::CraftMatch match = crafting::findRecipe(craftGrid.data(),3,3,craftingAtTable);
    craftResult = match.found ? ItemStack{match.result,match.count,0} : ItemStack{};
    float rx=gx+dim*(s+p)+18;
    drawSlot(r,rx,gy,52,craftResult,mouseOver(rx,gy,52,52));
    if(mouseOver(rx,gy,52,52) && (uiClicked(this) || g_platform.input.mousePressed[1]) && match.found){
        int max = itemInfo(match.result).maxStack;
        int have = (cursor.id==match.result) ? cursor.count : 0;
        if(cursor.id==I_NONE || (cursor.id==match.result && have+match.count<=max)){
            if(cursor.id==I_NONE){ cursor.id=match.result; cursor.dmg=0; cursor.count=match.count; }
            else cursor.count += match.count;
            crafting::consumeRecipe(craftGrid.data(),3,3,match);
            unlock("first_craft");
            workstationMsg="Crafted: " + crafting::allRecipes()[match.recipe].name;
            workstationMsgTimer=1.6f;
        }
    }

    // Recipe hints (the actual crafting happens in the grid above).
    float hx = W*0.5f + 150;
    r.drawText(hx, gy-28, "Recipe hints", 180,200,180,230,1.8f);
    const auto& recipes = crafting::allRecipes();
    for(size_t i=0;i<recipes.size() && i<14;i++)
        r.drawText(hx, gy+i*20, fitText(recipes[i].name, 250, 1.4f), 175,190,175,220,1.4f);

    // Inventory below the grid.
    float invY=330, is=42, ip=5;
    float iw=9*is+8*ip, ix=W*0.5f-iw*0.5f;
    for(int row=0;row<3;row++) for(int col=0;col<9;col++){
        int idx=9+row*9+col;
        float x=ix+col*(is+ip), y=invY+row*(is+ip);
        bool hov=mouseOver(x,y,is,is);
        drawSlot(r,x,y,is,player.inv.slots[idx],hov);
        if(hov && (uiClicked(this) || g_platform.input.mousePressed[1])) clickSlot(player.inv.slots[idx], g_platform.input.mousePressed[1]);
    }
    float hy=invY+3*(is+ip)+12;
    for(int col=0;col<9;col++){
        float x=ix+col*(is+ip);
        bool hov=mouseOver(x,hy,is,is);
        drawSlot(r,x,hy,is,player.inv.slots[col],hov);
        if(hov && (uiClicked(this) || g_platform.input.mousePressed[1])){
            if(uiClicked(this) && cursor.id==I_NONE) player.inv.selected=col;
            else clickSlot(player.inv.slots[col], g_platform.input.mousePressed[1]);
        }
    }
    if(workstationMsgTimer>0){
        workstationMsgTimer-=0.016f;
        r.drawText(ix,H-58,workstationMsg,255,255,150,255,1.8f);
    }
    r.drawText(ix,H-32,"LMB/RMB: move items  |  click result to craft  |  E/Esc: close", 190,190,190,220,1.4f);
}

void UI::drawFurnaceScreen(Renderer& r, Player& player, int W,int H){
    r.drawRect(0,0,(float)W,(float)H,0,0,0,0.72f);
    r.drawText(W*0.5f-100,46,"Furnace",255,255,255,255,4.0f);
    const float s=52,p=12;
    float cx=W*0.5f-(s*3+p*2)*0.5f, cy=130;
    const char* labels[]={"Input","Fuel","Output"};
    for(int i=0;i<3;i++){
        float x=cx+i*(s+p), y=cy;
        bool hov=mouseOver(x,y,s,s);
        drawSlot(r,x,y,s,furnaceSlots[i],hov);
        if(hov && (uiClicked(this) || g_platform.input.mousePressed[1])) clickSlot(furnaceSlots[i], g_platform.input.mousePressed[1]);
        r.drawText(x,y-26,labels[i],190,200,190,230,1.5f);
    }
    r.drawText(cx,cy+s+16,"Smelt time",190,200,190,230,1.5f);
    r.drawRect(cx,cy+s+42,s*3+p*2,14,0,0,0,0.6f);
    r.drawRect(cx+2,cy+s+44,(s*3+p*2-4)*clampf(furnaceCook/5.0f,0,1),10,0.95f,0.55f,0.15f,0.95f);
    r.drawRect(cx,cy+s+68,s*3+p*2,14,0,0,0,0.6f);
    float burnFrac = furnaceBurnMax>0 ? furnaceBurn/furnaceBurnMax : 0;
    r.drawRect(cx+2,cy+s+70,(s*3+p*2-4)*clampf(burnFrac,0,1),10,0.95f,0.75f,0.20f,0.95f);

    float invY=330, is=42, ip=5;
    float iw=9*is+8*ip, ix=W*0.5f-iw*0.5f;
    for(int row=0;row<3;row++) for(int col=0;col<9;col++){
        int idx=9+row*9+col;
        float x=ix+col*(is+ip), y=invY+row*(is+ip);
        bool hov=mouseOver(x,y,is,is);
        drawSlot(r,x,y,is,player.inv.slots[idx],hov);
        if(hov && (uiClicked(this) || g_platform.input.mousePressed[1])) clickSlot(player.inv.slots[idx], g_platform.input.mousePressed[1]);
    }
    float hy=invY+3*(is+ip)+12;
    for(int col=0;col<9;col++){
        float x=ix+col*(is+ip);
        bool hov=mouseOver(x,hy,is,is);
        drawSlot(r,x,hy,is,player.inv.slots[col],hov);
        if(hov && (uiClicked(this) || g_platform.input.mousePressed[1])){
            if(uiClicked(this) && cursor.id==I_NONE) player.inv.selected=col;
            else clickSlot(player.inv.slots[col], g_platform.input.mousePressed[1]);
        }
    }
    r.drawText(ix,H-32,"Ores -> ingots, sand -> glass, logs -> charcoal. Coal and wood burn.",190,190,190,220,1.4f);
}

void UI::drawChestScreen(Renderer& r, Player& player, int W,int H){
    r.drawRect(0,0,(float)W,(float)H,0,0,0,0.72f);
    r.drawText(W*0.5f-100,46,"Chest",255,255,255,255,4.0f);
    r.drawText(W*0.5f-150,86,"Loot:  " + std::to_string(chestPos.x) + ", " +
              std::to_string(chestPos.y) + ", " + std::to_string(chestPos.z),180,200,180,220,1.5f);
    const float s=52,p=8;
    float cx=W*0.5f-(s*3+p*2)*0.5f, cy=130;
    for(int row=0;row<3;row++) for(int col=0;col<3;col++){
        int i=row*3+col;
        float x=cx+col*(s+p), y=cy+row*(s+p);
        bool hov=mouseOver(x,y,s,s);
        drawSlot(r,x,y,s,chestSlots[i],hov);
        if(hov && (uiClicked(this) || g_platform.input.mousePressed[1]))
            clickSlot(chestSlots[i], g_platform.input.mousePressed[1]);
    }

    float invY=330, is=42, ip=5;
    float iw=9*is+8*ip, ix=W*0.5f-iw*0.5f;
    for(int row=0;row<3;row++) for(int col=0;col<9;col++){
        int idx=9+row*9+col;
        float x=ix+col*(is+ip), y=invY+row*(is+ip);
        bool hov=mouseOver(x,y,is,is);
        drawSlot(r,x,y,is,player.inv.slots[idx],hov);
        if(hov && (uiClicked(this) || g_platform.input.mousePressed[1])) clickSlot(player.inv.slots[idx], g_platform.input.mousePressed[1]);
    }
    float hy=invY+3*(is+ip)+12;
    for(int col=0;col<9;col++){
        float x=ix+col*(is+ip);
        bool hov=mouseOver(x,hy,is,is);
        drawSlot(r,x,hy,is,player.inv.slots[col],hov);
        if(hov && (uiClicked(this) || g_platform.input.mousePressed[1])){
            if(uiClicked(this) && cursor.id==I_NONE) player.inv.selected=col;
            else clickSlot(player.inv.slots[col], g_platform.input.mousePressed[1]);
        }
    }
    r.drawText(ix,H-32,"LMB/RMB: move items  |  E/Esc: close  -  chests are filled once and stay that way",190,190,190,220,1.4f);
}

void UI::updateAndDraw(Renderer& r, World& world, Player& player, Network& net, float dt){
    hosting = net.isHosting();
    if(dt > 0.0001f){
        float inst = 1.0f/dt;
        if(inst > 240.0f) inst = 240.0f;
        fps = fps*0.92f + inst*0.08f;
    }
    // mouse state from platform
    mx = 0; my = 0; // will be read from Win32 cursor
    POINT p; GetCursorPos(&p); ScreenToClient(g_platform.hwnd, &p); mx=p.x; my=p.y;
    mdown = g_platform.input.mouseButtons[0];
    mclick = g_platform.input.mousePressed[0];

    int W=g_platform.width, H=g_platform.height;
    r.set2D(W,H);

    if(screen==Screen::MainMenu){ drawMainMenu(r,W,H); }
    else if(screen==Screen::CreateWorld){ drawCreateWorld(r,W,H); }
    else if(screen==Screen::Settings){ drawSettings(r,W,H); }
    else if(screen==Screen::Multiplayer || screen==Screen::MultiplayerHost || screen==Screen::MultiplayerJoin){ drawMultiplayer(r,net,W,H); }
    else if(screen==Screen::Singleplayer){
        // list worlds
        r.drawRect(0,0,(float)W,(float)H,0.05f,0.07f,0.09f,0.96f);
        r.drawText(W*0.5f-150,80,"Singleplayer",240,240,240,255,4.0f);
        auto worlds = SaveSystem::listWorlds("saves");
        float x=W*0.5f-260,y=170;
        if(worlds.empty()) r.drawText(x,y,"No worlds yet. Create one.",220,220,220,220,2.0f);
        for(size_t i=0;i<worlds.size() && i<8;i++){
            if(button(r,x,y+(float)i*50,520,40, "Play: " + worlds[i])){ statusLine = "LOAD_WORLD:" + worlds[i]; screen=Screen::InGame; }
        }
        if(button(r,x,H-120,520,44,"Create New World")) screen=Screen::CreateWorld;
        if(button(r,x,H-60,520,44,"Back")) screen=Screen::MainMenu;
    }
    else if(screen==Screen::Pause){ drawPauseMenu(r,player,W,H); }
    else if(screen==Screen::Inventory){ drawInventoryScreen(r,player,W,H); }
    else if(screen==Screen::Crafting){ drawCraftingScreen(r,player,W,H); }
    else if(screen==Screen::Furnace){ drawFurnaceScreen(r,player,W,H); }
    else if(screen==Screen::Chest){ drawChestScreen(r,player,W,H); }
    else if(screen==Screen::Achievements){
        r.drawRect(0,0,(float)W,(float)H,0,0,0,0.5f);
        r.drawText(W*0.5f-120,80,"Achievements",255,255,255,255,4.0f);
        float x=W*0.5f-260,y=170;
        for(size_t i=0;i<achievements.size();i++){
            auto &a=achievements[i];
            r.drawText(x,y+i*34, (a.unlocked?"[+] ":"[ ] ") + a.title, a.unlocked?120:180, a.unlocked?255:180, 120, 255, 2.0f);
        }
        if(button(r,x,H-80,520,44,"Back")) screen=Screen::Pause;
    }
    else if(screen==Screen::Chat){
        // chat overlay
        r.drawRect(20,(float)H-140, 700, 110, 0,0,0,0.35f);
        int start = std::max(0,(int)chatLines.size()-5);
        float yy = (float)H-130;
        for(int i=start;i<(int)chatLines.size();i++){ r.drawText(28,yy, chatLines[i], 255,255,255,230,1.8f); yy+=20; }
        r.drawRect(20,(float)H-28, 700, 24, 0,0,0,0.6f);
        r.drawText(28,(float)H-24, "> " + chatInput + "_", 255,255,200,255,1.8f);
    }
    else if(screen==Screen::Death){
        r.drawRect(0,0,(float)W,(float)H,0.3f,0,0,0.5f);
        r.drawText(W*0.5f-120,150,"You Died",255,120,120,255,5.0f);
        if(button(r,W*0.5f-150,260,300,44,"Respawn")){ player.respawn(world); screen=Screen::InGame; g_platform.setMouseCapture(true); }
    }
    else {
        // In-game HUD
        // crosshair
        r.drawRect(W*0.5f-8, H*0.5f-1, 16,2, 1,1,1,0.9f);
        r.drawRect(W*0.5f-1, H*0.5f-8, 2,16, 1,1,1,0.9f);
        if(mining){
            float frac = clampf(mineProgress,0.0f,1.0f);
            r.drawRect(W*0.5f-62, H*0.5f+30, 124, 12, 0,0,0,0.65f);
            r.drawRect(W*0.5f-60, H*0.5f+32, 120*frac, 8, 0.85f,0.85f,0.85f,0.95f);
        }
        drawHotbar(r,player,W,H);
        drawHeldHand(r,player,W,H);
        // chat lines small
        int start = std::max(0,(int)chatLines.size()-6);
        float yy = H-170;
        for(int i=start;i<(int)chatLines.size();i++){ r.drawText(20,yy, chatLines[i], 255,255,255,200,1.6f); yy+=18; }
        if(showDebug){
            char buf[256]; snprintf(buf,sizeof(buf),"XYZ: %.1f %.1f %.1f  Seed:%u  Time:%.2f  Biome:%s",
                player.pos.x,player.pos.y,player.pos.z,world.seed,world.timeOfDay,
                world.biomeNameAt((int)floorf(player.pos.x),(int)floorf(player.pos.z)));
            r.drawText(10,10,buf,255,255,255,220,1.6f);
            r.drawText(10,28, "Chunks: " + std::to_string(world.chunks.size()) + "  Mobs: " + std::to_string(0) + "  " + net.status, 255,255,255,200,1.6f);
        } else {
            r.drawText(10,10, "PubCraft alpha  | F5 view  | E inventory  | C crafting  | T chat  | Esc menu", 230,230,230,180,1.6f);
        }
        if(!statusLine.empty() && statusLine.rfind("CREATE_WORLD:",0)!=0 && statusLine.rfind("LOAD_WORLD:",0)!=0 && statusLine!="SAVE_WORLD" && statusLine!="EXIT_TO_MENU"){
            r.drawText(10, H-200, statusLine, 255,255,160,220,1.8f);
        }
        if(settings.showFps){
            char fb[64]; snprintf(fb,sizeof(fb),"%.0f FPS", fps);
            r.drawText(W-105, 10, fb, 230,230,230,200, 1.6f);
        }
    }

    // Damage feedback: a short red flash whenever a zombie (or anything else) hits.
    if(damageFlash>0){
        damageFlash = std::max(0.0f, damageFlash-dt);
        r.drawRect(0,0,(float)W,(float)H, 0.8f,0.05f,0.05f, damageFlash*0.55f);
    }

    // Item held by the mouse in inventory / workstation screens.
    if((screen==Screen::Inventory || screen==Screen::Crafting || screen==Screen::Furnace || screen==Screen::Chest) &&
       cursor.id!=I_NONE && cursor.count>0){
        r.drawItemIcon(cursor.id, mx-16, my-16, 34);
        if(cursor.count>1) r.drawText(mx+8, my+6, std::to_string(cursor.count), 255,255,255,255,1.5f);
    }
}
