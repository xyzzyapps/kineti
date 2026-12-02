#pragma once

#include "game.h"

namespace duel {

class DuelRenderer2D {
public:
    DuelRenderer2D() = default;
    ~DuelRenderer2D();

    bool init();
    void shutdown();

    void render(const DuelGame& game, int width, int height, b2Vec2 mouseWorld);

    // Maps screen pixel coordinates (top-left origin) into 2D arena meters.
    static b2Vec2 screenToWorld(float px, float py, int width, int height);

private:
    struct Vertex {
        float x, y;
        float r, g, b, a;
    };

    void addTri(b2Vec2 p0, b2Vec2 p1, b2Vec2 p2, float r, float g, float bl, float al);
    void addQuadOriented(b2Vec2 center, float angle, float hw, float hh,
                         float r, float g, float b, float a);
    void addBoxOutline(b2Vec2 center, float angle, float hw, float hh, float thickness,
                       float r, float g, float b, float a);
    void addCircle(b2Vec2 center, float radius, int segs,
                   float r, float g, float b, float a);
    void addLine(b2Vec2 p0, b2Vec2 p1, float halfThick,
                 float r, float g, float bl, float al);

    void drawEnvironment(const DuelGame& game);
    void drawFighterBareBones(const FighterState& f, int idx);
    void drawFighterOutlawSheriff(const FighterState& f, int idx);
    void drawFighterMecha(const FighterState& f, int idx);
    void drawTracersAndFx(const DuelGame& game, b2Vec2 mouseWorld);

    unsigned int mProgram = 0;
    unsigned int mVao = 0;
    unsigned int mVbo = 0;
    int mProjLoc = -1;
    std::vector<Vertex> mVerts;
    bool mInitialized = false;
};

}  // namespace duel
