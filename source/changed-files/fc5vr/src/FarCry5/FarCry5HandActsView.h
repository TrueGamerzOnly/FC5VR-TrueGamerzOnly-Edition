#pragma once
// handacts (v54): the little the camera code (FarCry5Stereo.cpp, slow to build) needs of FarCry5HandActs2.h.
#include <glm/glm.hpp>
namespace fc5::acts2
{
    float breath_step(bool close);   // render thread: the gun at the eye in both hands
    float breath();                  // 0..1 held
    void  note_binoc(float mag);     // the binoculars' magnification now (1: none)
    float binoc();
    bool  zip_now();                 // v59: on a zipline (the game's player states)
    bool  carry_now();               // lifting or carrying a body, and 0.4 s after
    bool  scripted_now();            // a scripted animation of the player's
    // The free hand onto the zipline's cable: rot, pos: its controller (world), moved when true. how: who draws it, for the log.
    bool  zip_hand(int frame, int side, glm::mat3& rot, glm::vec3& pos, const char* how);
}
