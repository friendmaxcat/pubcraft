#include "audio.hpp"
#include <mmsystem.h>

bool Audio::init(){ return true; }
void Audio::shutdown(){}
void Audio::setVolume(float v){ m_volume = clampf(v,0,1); }

void Audio::beep(int freq, int ms){
    if(m_volume <= 0.01f) return;
    // Keep very short to avoid noticeable stalls.
    ::Beep(freq, ms);
}
void Audio::playClick(){ /* non-blocking click via message beep */ if(m_volume>0.01f) MessageBeep(MB_OK); }
void Audio::playDig(){ beep(220, 15); }
void Audio::playPlace(){ beep(330, 15); }
void Audio::playHurt(){ beep(120, 30); }
