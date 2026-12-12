// raycast.h

#ifndef RAYCAST_H
#define RAYCAST_H

#include <vector>
#include <cstdint>
#include <windows.h>

#include "basement.h"

//
// Raycast hit information
//
struct RaycastHit
{
    float distance; // Distance to the wall hit (in map units)
    int side;       // Side of the wall hit (0 for vertical, 1 for horizontal)
    bool hitWall;   // true if hit actual wall, false if just reached far distance
    int mapX;       // Map cell X coordinate of hit
    int mapY;       // Map cell Y coordinate of hit
    float wallX;    // Exact hit point on wall (0..1 along wall surface)
    float cosCorr;  // Perpendicular-distance correction for projection
};

//
// Player struct
//
struct RaycastPlayer
{
    float x, y;      // Player position (in map units)
    float angle;     // Player view angle (in radians)
    float fov;       // Field of view (in radians)
    float walkSpeed; // Walking speed
    float runSpeed;  // Running speed
};

// Shader constant layout shared by Vulkan and D3D11.
struct RaycastConstants
{
    float playerX, playerY, playerAngle, playerFOV;
    uint32_t screenWidth, screenHeight, mapWidth, mapHeight;
    float visualScale, torchRange, falloffMul, fovMul;
    uint32_t supersample;
    float wallHeightUnits;
    uint32_t measuredFPS;
    float mapOverlayZoom;
};

RaycastConstants makeRaycastConstants(const TileMap &map, uint32_t width, uint32_t height);

//
// Utility for degrees to radians
//
constexpr float deg2rad(float deg) { return deg * 3.14159265358979323846f / 180.0f; }

//==============================================================================

//
// Function Prototypes
//
bool initializePlayerFromMap(const TileMap &tileMap, RaycastPlayer &player);
RaycastHit castRay(const TileMap &tileMap,
                   float posX,
                   float posY,
                   float rayDirX,
                   float rayDirY);
void accumulateColumn(int x,
                      const RaycastHit &hit,
                      float rayDirX, float rayDirY,
                      int screenH,
                      float halfW,
                      float halfH,
                      const float *screenFactors,
                      float torchRange,
                      float fovTangent,
                      std::vector<float> &acc_r,
                      std::vector<float> &acc_g,
                      std::vector<float> &acc_b);
void drawCrosshair(uint8_t *fb, size_t pitch, int w, int h);
void drawMeasuredFpsOverlay(
    uint8_t *framebuffer, size_t pitch, int width, int height);
void renderChunk(const TileMap &tileMap,
                 const RaycastPlayer &player,
                 uint8_t *framebuffer,
                 size_t pitch,
                 int screenWidth,
                 int screenHeight,
                 int supersample,
                 int startX,
                 int endX);
void renderRaycastView(const TileMap &tileMap,
                       const RaycastPlayer &p,
                       uint8_t *fb,
                       size_t pitch,
                       int w,
                       int h);
void handleRaycastMouseMove();
void handleRaycastMouseDelta(int deltaX, int deltaY);
void raycastKeyDown(WPARAM key);
void raycastKeyUp(WPARAM key);
void resetRaycastInput();
void updateRaycasterMovement();
void initRaycaster();
void updateFogOfWar();

#endif // RAYCAST_H
