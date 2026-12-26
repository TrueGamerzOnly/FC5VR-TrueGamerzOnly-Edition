#pragma once
// handhud on|off (personal build, saved, default on): the HUD's weapon, compass and objective readouts on the back of the free hand (FarCry5HandHud.cpp).
// handhudpos out thumb elbow (m, default 0.055 0 0), handhudsize m (width, default 0.15).
#include <iosfwd>
#include <string>

namespace fc5::handhud
{
    bool on();
    bool command(const std::string& cmd, const std::string& arg, float fv, std::istream& rest, bool& persist);
    void draw_menu(std::string& cmds);
}
