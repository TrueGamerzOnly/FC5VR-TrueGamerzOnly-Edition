#pragma once
// scopegrab (personal build): is the other hand on the gun's scope? Pure geometry, so it is tested on the PC (scopegrabtest.cpp).
#include <algorithm>
#include <glm/glm.hpp>

namespace fc5::scopegrab
{
    struct Hit { bool on{ false }; float scope{ 9.0f }, up{ 0.0f }, fore{ 9.0f }; };   // m: to the scope's body, above its axis, to the fore-end's grab point
    // gun: the gun as drawn (barrel along -z, up +y); eyepiece: on the gun, in its axes; fore: the fore-end's grab point ahead of the weapon hand.
    // The scope's body: from 3 cm behind the eyepiece to 22 cm ahead of it. The hand must be nearer it than the fore-end and not under the scope
    // (more than 2 cm under its axis is a hand on the handguard or the magazine).
    // Within 9 cm of the fore-end's point it is always the fore-end (the player's own grabs there: 5 to 9 cm off it).
    inline Hit test(const glm::mat4& gun, const glm::vec3& eyepiece, float fore, const glm::vec3& hand, float reach)
    {
        const glm::vec3 h = glm::transpose(glm::mat3{ gun }) * (hand - glm::vec3{ gun[3] });
        const float     z = std::clamp(h.z, eyepiece.z - 0.22f, eyepiece.z + 0.03f);
        Hit             r;
        r.scope = glm::length(h - glm::vec3{ eyepiece.x, eyepiece.y, z });
        r.up    = h.y - eyepiece.y;
        r.fore  = glm::length(h - glm::vec3{ 0.0f, 0.0f, -fore });
        r.on    = r.scope < reach && r.up > -0.02f && r.fore > 0.09f && r.scope < r.fore;
        return r;
    }
}