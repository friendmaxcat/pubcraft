#pragma once
#include "common.hpp"

class Audio {
public:
    bool init();
    void shutdown();
    void playClick();
    void playDig();
    void playPlace();
    void playHurt();
    void setVolume(float v); // 0..1
    float volume() const { return m_volume; }
private:
    float m_volume = 0.7f;
    void beep(int freq, int ms);
};