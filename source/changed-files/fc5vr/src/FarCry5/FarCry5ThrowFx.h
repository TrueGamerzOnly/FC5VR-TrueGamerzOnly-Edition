#pragma once
// throwprops (personal build): flames and fuse sparks drawn into the eye pictures (FarCry5ThrowFx.cpp).
#include <istream>
#include <string>
#include <glm/glm.hpp>

namespace fc5::throwfx
{
    enum Type { kFlame = 1, kLighterFlame = 2, kFuse = 3 };
    bool      on();
    void      set_on(bool v);
    glm::vec3 lighter_at();   // the lighter in the other hand, and the pulled pin's ring: from the controller, its axes (right, up, back), metres
    glm::vec3 pin_at();
    void      add(int frame, int type, const glm::vec3& pos, const glm::vec3& axis, float half_w, float h, float k);   // world; k 0..1 its strength
    bool      command(const std::string& cmd, const std::string& arg, float fv, std::istream& rest, bool& persist);
}
