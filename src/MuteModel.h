#pragma once
#include <array>

// Mute model (EZS-005). One source of truth: the console's own muted[channel][bus] array.
// This class holds a reference to it and never keeps a second copy of mute state.
// Knob press = mute everywhere (Personal + Audience + Voice chat). VOD 1 to 3 are recording feeds and stay as they are.
// Flat button press = mute to the stream audience only (Audience bus). Discord (Voice chat) is not touched.
// Each channel has a knob action and a button action (the two reference drop-downs). Defaults follow the rule above.
namespace ez {
class MuteModel {
public:
    using Matrix=std::array<std::array<bool,6>,8>;
    enum Bus { personal=0, audience=1, voiceChat=2 };
    enum Action { everywhere, audienceOnly, personalOnly };
    enum State { none, onlyAudience, muteAll, mixed };
    static constexpr int everywhereMask=(1<<personal)|(1<<audience)|(1<<voiceChat);

    explicit MuteModel(Matrix& state):muted(state){}

    void setKnobAction(int ch,Action a){knob[size_t(ch)]=a;}
    void setButtonAction(int ch,Action a){button[size_t(ch)]=a;}
    Action knobAction(int ch)const{return knob[size_t(ch)];}
    Action buttonAction(int ch)const{return button[size_t(ch)];}

    // Each press returns the bit mask of buses that changed, so the caller can resend only those.
    int knobPress(int ch){return press(ch,knob[size_t(ch)]);}
    int flatPress(int ch){return press(ch,button[size_t(ch)]);}

    State state(int ch)const{
        const auto& m=muted[size_t(ch)];
        if (m[personal] && m[audience] && m[voiceChat]) return muteAll;
        if (m[personal] || m[voiceChat]) return mixed;
        return m[audience] ? onlyAudience : none;
    }
private:
    int press(int ch,Action a){
        auto& m=muted[size_t(ch)];
        int changed=0;
        auto set=[&](int bus,bool value){if(m[size_t(bus)]!=value){m[size_t(bus)]=value;changed|=1<<bus;}};
        if(a==audienceOnly){set(audience,!m[audience]);return changed;}
        if(a==personalOnly){set(personal,!m[personal]);return changed;}
        const bool target=state(ch)!=muteAll;
        set(personal,target);set(audience,target);set(voiceChat,target);
        return changed;
    }
    Matrix& muted;
    std::array<Action,8> knob{everywhere,everywhere,everywhere,everywhere,everywhere,everywhere,everywhere,everywhere};
    std::array<Action,8> button{audienceOnly,audienceOnly,audienceOnly,audienceOnly,audienceOnly,audienceOnly,audienceOnly,audienceOnly};
};
}
