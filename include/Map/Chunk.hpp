#ifndef __MAP_CHUNK_H__
#define __MAP_CHUNK_H__
#include <glm/glm.hpp>
#include <vector>
#include "NDS/System/Archive.hpp"
#include "glm/ext/vector_float3.hpp"

namespace MapGraphicsHandler {
    void InitShaders();
    void ClearModelCache();
    void Cleanup();
}

struct MapChunkHeader {
    uint8_t mAreaID;
    uint8_t mMovemModelID;
    uint16_t mMatrixID;
    uint16_t mScriptID;
    uint16_t mSpScriptID;
    uint16_t mMsgID;
    uint16_t mBgmDayID;
    uint16_t mBgmNightID;
    uint16_t mEncDataID;
    uint16_t mEventDataID;
    uint8_t mPlaceNameID;
    uint8_t mTextBoxType;
    uint8_t mWeatherID;
    uint8_t mCameraID;
    uint8_t mMapType;
    uint8_t mBattleBgType;
    uint8_t mBicycleFlag;
    uint8_t mDashFlag;
    uint8_t mEscapeFlag;
    uint8_t mFlyFlag;
    uint8_t mKantoFlag;
    void Read(bStream::CStream&, uint32_t);
};

struct Building {
    uint32_t mModelID;
    float x, y, z;
    float rx, ry, rz;
    float l, w, h;
    uint32_t unk1, unk2;
    uint32_t mPickID { 0 };
};

struct TerrainVertex {
    glm::vec3 mPosition;
    glm::vec2 mTexCoord;
};

struct TerrainPlate {
    glm::vec2 mTopLeft, mBottomRight;
    glm::vec3 mNormal;
    float mConst;
};

struct TerrainStrip {
    float mScanline;
    uint16_t mStripSize;
    uint16_t mStripStart;
};

struct Terrain {
    std::vector<TerrainStrip> mStrips {};
    std::vector<TerrainPlate> mPlates {};
    std::vector<uint16_t> mPlateGroups {};
};

class MapChunk {
    std::vector<Building> mBuildings {};
    std::vector<uint8_t> mModelData {};
    std::vector<uint8_t> mBDHCData {};

    uint32_t mTerrainVAO { 0 }, mTerrainVBO { 0 }, mTerrainVertexCount { 0 };
    uint32_t mCollisionTextures[2] { 0xFFFFFFFF, 0xFFFFFFFF };
    
public:
    uint16_t mID;

    Terrain mTerrain {};
    
    std::array<std::pair<uint8_t, uint8_t>, 1024> mTileAttributes {};
    std::vector<Building> GetBuildings() { return mBuildings; }

    Building* Select(uint32_t id);

    void LoadGraphics(std::shared_ptr<Palkia::Nitro::File> mapTex, std::shared_ptr<Palkia::Nitro::Archive> buildModels);
    void GeneratePermsTextures();
    void GenerateBDHCGeometry();
    
    void RemoveBuilding(uint32_t i) {
        mBuildings.erase(mBuildings.begin() + (std::size_t)i);
    }

    Building* AddBuilding(Building b) {
        mBuildings.push_back(b);
        return &mBuildings.back();
    }

    void ImportChunkNSBMD(std::string path);
    void ExportChunkNSBMD(std::string path);
    
    void Draw(uint8_t cx, uint8_t cy, uint8_t cz, glm::mat4 v, bool drawPerms=false, int overlayScale=8);
    void Save(std::shared_ptr<Palkia::Nitro::Archive> archive);

    uint32_t GetPermsImage() { return mCollisionTextures[0]; }

    MapChunk(bStream::CStream&, std::string);
    MapChunk();
    ~MapChunk();
};

#endif