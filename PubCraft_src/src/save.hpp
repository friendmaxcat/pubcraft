#pragma once
#include "common.hpp"
#include "world.hpp"
#include "player.hpp"

class SaveSystem {
public:
    static bool saveWorld(const World& world, const Player& player, const std::string& dir);
    static bool loadWorld(World& world, Player& player, const std::string& dir);
    static std::vector<std::string> listWorlds(const std::string& root="saves");
};