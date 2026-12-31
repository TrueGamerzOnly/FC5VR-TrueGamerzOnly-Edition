// handacts (FarCry5HandActs.h): the switches, the player's health and the head's height between the threads.
#include "FarCry5HandActs.h"

#include <imgui.h>
#include <spdlog/spdlog.h>

#include <atomic>
#include <chrono>
#include <cstdlib>

namespace fc5::acts
{
    namespace
    {
        std::atomic<bool>    g_smack{ true }, g_wrap{ true }, g_zip{ true }, g_crouch{ true }, g_cargun{ true }, g_recentred{ false };
        std::atomic<float>   g_drop{ 0.0f }, g_crouch_m{ 0.32f }, g_hp{ -1.0f };
        std::atomic<int64_t> g_hurt_ms{ -1000000 };
        int64_t now_ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    }

    void note_health(float hp)
    {
        const float was = g_hp.exchange(hp);
        if (was >= 0.0f && hp < was - 0.05f) g_hurt_ms = now_ms();
    }
    bool  hurt() { return now_ms() - g_hurt_ms.load() < 5000; }
    void  note_drop(float m) { g_drop = m; }
    float head_drop() { return g_drop.load(); }
    void  note_recentred() { g_recentred = true; }
    bool  take_recentred() { return g_recentred.exchange(false); }
    bool  smack_on() { return g_smack.load(); }
    bool  wrap_on() { return g_wrap.load(); }
    bool  zip_on() { return g_zip.load(); }
    bool  crouch_on() { return g_crouch.load(); }
    float crouch_m() { return g_crouch_m.load(); }
    bool  cargun_on() { return g_cargun.load(); }

    bool command(const std::string& cmd, const std::string& arg, bool& persist)
    {
        if (cmd == "bodycrouchcm") {
            g_crouch_m = std::clamp(arg.empty() ? 32.0f : float(std::atof(arg.c_str())), 15.0f, 70.0f) * 0.01f;
            persist    = true;
            return true;
        }
        std::atomic<bool>* v = cmd == "smackhands" ? &g_smack : cmd == "wraphands" ? &g_wrap : cmd == "ziphands" ? &g_zip : cmd == "bodycrouch" ? &g_crouch : cmd == "cargun" ? &g_cargun : nullptr;
        if (!v) return false;
        *v      = arg.empty() || arg == "on" || arg == "1" || arg == "true";
        persist = true;
        return true;
    }

    void draw_menu(std::string& cmds, const std::function<void(const char*)>& hint)
    {
        auto box = [&](const char* label, const char* cmd, bool v, const char* text) {
            if (ImGui::Checkbox(label, &v)) cmds += std::string{ cmd } + (v ? " on\n" : " off\n");
            hint(text);
        };
        box("Crouch by crouching##bodycrouch", "bodycrouch", crouch_on(), "Lower your head and the game crouches, stand up and it stands. The right stick still crouches. Sat down to play? Pull the right stick down once: that height is the standing one from then on.");
        if (crouch_on()) {
            int cm = int(std::lround(crouch_m() * 100.0f));
            if (ImGui::SliderInt("How far down (cm)##bodycrouchcm", &cm, 15, 70)) cmds += "bodycrouchcm " + std::to_string(cm) + "\n";
            hint("How far under your standing height your head has to go. Standing up again counts from a little over half of that.");
        }
        box("Pat out fire and bees##smackhands", "smackhands", smack_on(), "On fire: shake or pat with either hand, three times quickly. Bees: pat your arm or body with an open hand. Holding right B still works.");
        box("Heal by wrapping your arm##wraphands", "wraphands", wrap_on(), "Take one hand one and a half times round your other forearm, as with a bandage (once is enough while the game shows its heal button). You feel a tick each half round. Holding right B still works.");
        box("Grab ziplines##ziphands", "ziphands", zip_on(), "Under a zipline, reach over your head with the free hand and grip. Hold on for the ride, let go to drop. Right A still works.");
        box("Vehicle guns with the hand on the wheel##cargun", "cargun", cargun_on(), "In a vehicle with its own guns the right trigger shoots them while you hold the wheel, the gas stays on and no pistol is drawn. The first shots in a vehicle find out if it has guns.");
    }
}
