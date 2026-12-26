#include <cstddef>
#include <cstring>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <NDS/Assets/NSBMD.hpp>
#include <NDS/Assets/NSBTX.hpp>
#include <vector>
#include "IDManager.hpp"
#include "Map/Chunk.hpp"
#include "Util.hpp"
#include "bstream/bstream.h"
#include "glad/glad.h"
#include "glm/ext/vector_float2.hpp"
#include "stb_image_write.h"

namespace MapGraphicsHandler {
    std::map<uint16_t, Palkia::Formats::NSBMD*> mLoadedChunkModels;
    std::map<uint16_t, Palkia::Formats::NSBMD*> mLoadedModels;

    uint32_t mChunkProgram = 0xFFFFFFFF;
    uint32_t mTerrainProgram = 0xFFFFFFFF;

    const char* map_vtx_shader_source = "#version 460\n\
        #extension GL_ARB_separate_shader_objects : enable\n\
        layout(location = 0) in vec3 inPosition;\n\
        layout(location = 1) in vec3 inNormal;\n\
        layout(location = 2) in vec3 inColor;\n\
        layout(location = 3) in vec2 inTexCoord;\n\
        layout(location = 4) in int inMtxIdx; \n\
        \
        uniform mat4 transform;\n\
        uniform mat4 stackMtx;\n\
        uniform mat4 scaleMtx;\n\
        \
        layout(location = 0) out vec2 fragTexCoord;\n\
        layout(location = 1) out vec3 fragVtxColor;\n\
        layout(location = 2) out vec3 fragPos;\n\
        \
        void main()\n\
        {\
            gl_Position = transform * stackMtx * scaleMtx * vec4(inPosition, 1.0);\n\
            fragVtxColor = inColor;\n\
            fragTexCoord = inTexCoord;\n\
            fragPos = inPosition;\n\
        }\
    ";
    
    const char* map_frg_shader_source = "#version 460\n\
        #extension GL_ARB_separate_shader_objects : enable\n\
        \
        layout(binding = 0) uniform sampler2D texSampler;\n\
        layout(binding = 1) uniform sampler2D permTexSampler;\n\
        uniform mat3x2 texMatrix;\n\
        uniform uint chunkid;\n\
        uniform int scale;\n\
        layout(location = 0) in vec2 fragTexCoord;\n\
        layout(location = 1) in vec3 fragVtxColor;\n\
        layout(location = 2) in vec3 fragPos;\n\
        \
        layout(location = 0) out vec4 outColor;\n\
        layout(location = 1) out uint outPick;\n\
        \
        void main() {\n\
          vec4 texel = texture(texSampler, (texMatrix * vec3(fragTexCoord, 0)).xy);\n\
          if (texel.a < 1.0 / 255.0) discard;\n\
          vec2 permTexPos = (fragPos.xz / scale) + 0.5;\n\
          vec4 permColor = texture(permTexSampler, permTexPos.xy);\n\
          outColor = mix((texel * vec4(fragVtxColor.rgb, 1.0)), permColor, 0.3);\n\
          outPick = chunkid << 16 | (uint(permTexPos.y * 32) * 32 + uint(permTexPos.x * 32));\n\
        }\n\
    ";

    const char* terrain_vtx_shader_source = "#version 460\n\
        layout (location = 0) in vec3 position;\n\
        layout (location = 1) in vec2 texcoord;\n\
        layout (location = 0) out vec2 fragTexCoord;\n\
        uniform mat4 transform;\n\
        void main()\n\
        {\n\
            gl_Position = transform * vec4(position + vec3(0,0.5,0), 1.0);\n\
            fragTexCoord = texcoord;\n\
        }\
        ";
    
    const char* terrain_frg_shader_source = "#version 460\n\
        layout(location = 0) in vec2 fragTexCoord;\n\
        uniform int id;\n\
        uniform bool inBorder;\n\
        out vec4 outColor;\n\
        out int outPick;\n\
        void main()\n\
        {\n\
            outColor = (vec4(0.77, 0.63, 0.90, 0.5) * int(!inBorder)) + (vec4(0.77, 0.63, 0.90, 0.5) * int(inBorder));\n\
            outPick = id;\n\
        }\
        ";

    
    void ClearModelCache(){
        for(auto [id, model] : mLoadedChunkModels){
            delete model;
        }

        for(auto [id, model] : mLoadedModels){
            delete model;
        }

        mLoadedChunkModels.clear();
        mLoadedModels.clear();
    }


    void InitShader(uint32_t& program, const char* vtx, const char* frag){
        char glErrorLogBuffer[4096];
        uint32_t vs = glCreateShader(GL_VERTEX_SHADER);
        uint32_t fs = glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(vs, 1, &vtx, NULL);
        glShaderSource(fs, 1, &frag, NULL);
        glCompileShader(vs);
        int32_t status;
        glGetShaderiv(vs, GL_COMPILE_STATUS, &status);
        if(status == GL_FALSE){
            int32_t infoLogLength;
            glGetShaderiv(vs, GL_INFO_LOG_LENGTH, &infoLogLength);
            glGetShaderInfoLog(vs, infoLogLength, NULL, glErrorLogBuffer);
            printf("[Cresselia]: Compile failure in vertex shader:\n%s\n", glErrorLogBuffer);
        }
        glCompileShader(fs);
        glGetShaderiv(fs, GL_COMPILE_STATUS, &status);
        if(status == GL_FALSE){
            int32_t infoLogLength;
            glGetShaderiv(fs, GL_INFO_LOG_LENGTH, &infoLogLength);
            glGetShaderInfoLog(fs, infoLogLength, NULL, glErrorLogBuffer);
            printf("[Cresselia]: Compile failure in fragment shader:\n%s\n", glErrorLogBuffer);
        }
        program = glCreateProgram();
        glAttachShader(program, vs);
        glAttachShader(program, fs);
        glLinkProgram(program);
        glGetProgramiv(program, GL_LINK_STATUS, &status);
        if(GL_FALSE == status) {
            int32_t logLen;
            glGetProgramiv(program, GL_INFO_LOG_LENGTH, &logLen);
            glGetProgramInfoLog(program, logLen, NULL, glErrorLogBuffer);
            printf("[Cresselia]: Shader Program Linking Error:\n%s\n", glErrorLogBuffer);
        }
        glDetachShader(program, vs);
        glDetachShader(program, fs);
        glDeleteShader(vs);
        glDeleteShader(fs);
    }

    void InitShaders(){
        if(mChunkProgram == 0xFFFFFFFF){
            InitShader(mChunkProgram, map_vtx_shader_source, map_frg_shader_source);
        }
    
        if(mTerrainProgram == 0xFFFFFFFF){
            InitShader(mTerrainProgram, terrain_vtx_shader_source, terrain_frg_shader_source);
        }
    }

    void Cleanup(){
        glDeleteProgram(mChunkProgram);
        glDeleteProgram(mTerrainProgram);
    }
}

void MapChunkHeader::Read(bStream::CStream& stream, uint32_t gameCode){
    switch (gameCode){
    case (uint32_t)'EUPC': {
        mAreaID = stream.readUInt8();
        mMovemModelID = stream.readUInt8() & 0b11110000;
        mMatrixID = stream.readUInt16();
        mScriptID = stream.readUInt16();
        mSpScriptID = stream.readUInt16();
        mMsgID = stream.readUInt16();
        mBgmDayID = stream.readUInt16();
        mBgmNightID = stream.readUInt16();
        mEncDataID = stream.readUInt16();
        mEventDataID = stream.readUInt16();
        mPlaceNameID = stream.readUInt8();
        mTextBoxType = stream.readUInt8();
        mWeatherID = stream.readUInt8();
        mCameraID = stream.readUInt8();
        
        uint16_t data = stream.readUInt16();
        mMapType = data & 0b1111111;
        mBattleBgType = (data >> 7) & 0b1111111;

        uint8_t byte = (data >> 12) & 0b1111111;
        //uint8_t byte = stream.readUInt8();
        mBattleBgType = byte & 0b11110000;
        mBicycleFlag = byte & 0b00001000;
        mDashFlag = byte & 0b00000100;
        mEscapeFlag = byte & 0b00000010;
        mFlyFlag = byte & 0b00000001;
        break;
    }

    case (uint32_t)'EGPI' : {
        mEncDataID = stream.readUInt8();
        mAreaID = stream.readUInt8();
        uint16_t tmp = stream.readUInt16();
        mMovemModelID = tmp & 0b1111000000000000;
        //townmap x z = next 12  bits, 6 each
        mMatrixID = stream.readUInt16();
        mScriptID = stream.readUInt16();
        mSpScriptID = stream.readUInt16();
        mMsgID = stream.readUInt16();
        mBgmDayID = stream.readUInt16();
        mBgmNightID = stream.readUInt16();
        mEventDataID = stream.readUInt16();
        mPlaceNameID = stream.readUInt8();
        mTextBoxType = stream.readUInt8();

        uint32_t flags = stream.readUInt32();
        mKantoFlag = flags & 0b1;
        mWeatherID = flags & 0b01111111;
        mMapType = (flags << 8) & 0b1111;
        mFlyFlag = flags & 0b000010000;
        mEscapeFlag = flags & 0b00001000;
        mBicycleFlag = flags & 0b00000010;
        break;
    }

    default:
        break;
    }
}

void MapChunk::GenerateBDHCGeometry(){

    mTerrainVertexCount = mTerrain.mPlates.size() * 4;
    std::vector<TerrainVertex> vertices(mTerrainVertexCount);
    for(int p = 0; p < mTerrain.mPlates.size(); p+=4){
        TerrainPlate& plate = mTerrain.mPlates[p];
        vertices[p] = {
            glm::vec3(plate.mTopLeft.x, -((plate.mNormal.x * plate.mTopLeft.x + plate.mNormal.z * plate.mTopLeft.y + plate.mConst) / plate.mNormal.y), plate.mTopLeft.y),
            glm::vec2(0.0, 0.0)
        };
        vertices[p+1] = {
            glm::vec3(plate.mBottomRight.x, -((plate.mNormal.x * plate.mBottomRight.x + plate.mNormal.z * plate.mTopLeft.y + plate.mConst) / plate.mNormal.y), plate.mTopLeft.y),
            glm::vec2(1.0, 0.0)
        };
        vertices[p+2] = {
            glm::vec3(plate.mTopLeft.x, -((plate.mNormal.x * plate.mTopLeft.x + plate.mNormal.z * plate.mBottomRight.y + plate.mConst) / plate.mNormal.y), plate.mBottomRight.y),
            glm::vec2(0.0, 1.0)
        };
        vertices[p+3] = {
            glm::vec3(plate.mBottomRight.x, -((plate.mNormal.x * plate.mBottomRight.x + plate.mNormal.z * plate.mBottomRight.y + plate.mConst) / plate.mNormal.y), plate.mBottomRight.y),
            glm::vec2(1.0, 1.0)
        };
    }
    
    if(mTerrainVAO != 0){
        glDeleteBuffers(1, &mTerrainVBO);
        glDeleteVertexArrays(1, &mTerrainVAO);
    }
    
    glCreateBuffers(1, &mTerrainVBO);
    glNamedBufferStorage(mTerrainVBO, sizeof(TerrainVertex)*vertices.size(), vertices.data(), GL_DYNAMIC_STORAGE_BIT);

    glCreateVertexArrays(1, &mTerrainVAO);

    glVertexArrayVertexBuffer(mTerrainVAO, 0, mTerrainVBO, 0, sizeof(TerrainVertex));

    glEnableVertexArrayAttrib(mTerrainVAO, 0);
    glEnableVertexArrayAttrib(mTerrainVAO, 1);

    glVertexArrayAttribFormat(mTerrainVAO, 0, 3, GL_FLOAT, GL_FALSE, offsetof(TerrainVertex, mPosition));
    glVertexArrayAttribFormat(mTerrainVAO, 1, 2, GL_FLOAT, GL_FALSE, offsetof(TerrainVertex, mTexCoord));

    glVertexArrayAttribBinding(mTerrainVAO, 0, 0);
    glVertexArrayAttribBinding(mTerrainVAO, 1, 0);
}

void MapChunk::GeneratePermsTextures(){
    uint32_t permsDataTexture[32*32];
    for(std::size_t y = 0; y < 32; y++){
        for(std::size_t x = 0; x < 32; x++){
            uint8_t move = mTileAttributes[(y * 32) + x].second;
            if(move == 0x80){
                permsDataTexture[y * 32 + x] = 0xFF0000FF;
            } else {
                permsDataTexture[y * 32 + x] = 0xFF00FF00;
            }
        }
    }
    
    glBindTexture(GL_TEXTURE_2D, mCollisionTextures[0]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, permsDataTexture);
}

void MapChunk::LoadGraphics(std::shared_ptr<Palkia::Nitro::File> mapTex, std::shared_ptr<Palkia::Nitro::Archive> buildModels){
    bStream::CMemoryStream mapModelStream(mModelData.data(), mModelData.size(), bStream::Endianess::Little, bStream::OpenMode::In);
    Palkia::Formats::NSBMD* mapModel = new Palkia::Formats::NSBMD();
    mapModel->Load(mapModelStream);

    bStream::CMemoryStream mapTexStrm(mapTex->GetData(), mapTex->GetSize(), bStream::Endianess::Little, bStream::OpenMode::In);
    Palkia::Formats::NSBTX mapTextureSet;
    mapTextureSet.Load(mapTexStrm);

    mapModel->AttachNSBTX(&mapTextureSet);

    glGenTextures(2, mCollisionTextures);
    glBindTexture(GL_TEXTURE_2D, mCollisionTextures[0]);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    GeneratePermsTextures();

    /*
    glBindTexture(GL_TEXTURE_2D, mCollisionTextures[1]);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 512, 512, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);    
    glBindTexture(GL_TEXTURE_2D, 0);
    */

    GenerateBDHCGeometry();

    MapGraphicsHandler::mLoadedChunkModels[mID] = mapModel;

    //std::cout << "Building Count " << mBuildings.size() << std::endl;
    for(auto building : mBuildings){
        //std::cout << "Building ID " << building.mModelID << std::endl;
        if(!MapGraphicsHandler::mLoadedModels.contains(building.mModelID) && building.mModelID < buildModels->GetFileCount()){
            auto buildingModel = buildModels->GetFileByIndex(building.mModelID);
            bStream::CMemoryStream buildingModelStream(buildingModel->GetData(), buildingModel->GetSize(), bStream::Endianess::Little, bStream::OpenMode::In);
            MapGraphicsHandler::mLoadedModels[building.mModelID] = new Palkia::Formats::NSBMD();
            MapGraphicsHandler::mLoadedModels[building.mModelID]->Load(buildingModelStream);
        }
    }
}

void MapChunk::Draw(uint8_t cx, uint8_t cy, uint8_t cz, glm::mat4 v, bool drawPerms, int overlayScale){
    glm::mat4 chunkTransform = v * glm::translate(glm::mat4(1.0f), glm::vec3(cx * 512, cz, cy * 512));

    if(drawPerms){
        glUseProgram(MapGraphicsHandler::mChunkProgram);
        glUniformMatrix4fv(glGetUniformLocation(MapGraphicsHandler::mChunkProgram, "transform"), 1, 0, &chunkTransform[0][0]);
        glUniform1ui(glGetUniformLocation(MapGraphicsHandler::mChunkProgram, "chunkid"), static_cast<uint32_t>(mID));
        glUniform1i(glGetUniformLocation(MapGraphicsHandler::mChunkProgram, "scale"), overlayScale);
        glBindTextureUnit(1, mCollisionTextures[0]);

        if(MapGraphicsHandler::mLoadedChunkModels[mID] != nullptr){
            MapGraphicsHandler::mLoadedChunkModels[mID]->Render(chunkTransform, 0, MapGraphicsHandler::mChunkProgram);
        }
        glBindTextureUnit(0, 0);
        glBindTextureUnit(1, 0);
        glUseProgram(0);
    } else {
        if(MapGraphicsHandler::mLoadedChunkModels[mID] != nullptr){
            MapGraphicsHandler::mLoadedChunkModels[mID]->Render(chunkTransform, 0);
        }
        
        glUseProgram(MapGraphicsHandler::mTerrainProgram);
        glUniformMatrix4fv(glGetUniformLocation(MapGraphicsHandler::mTerrainProgram, "transform"), 1, 0, &chunkTransform[0][0]);
        glUniform1i(glGetUniformLocation(MapGraphicsHandler::mTerrainProgram, "id"), 0);

        glBindVertexArray(mTerrainVAO);
        glLineWidth(150.0f);
        glUniform1i(glGetUniformLocation(MapGraphicsHandler::mTerrainProgram, "inBorder"), 0);
        for(int i = 0; i < mTerrain.mPlates.size(); i+=3) glDrawArrays(GL_TRIANGLE_STRIP, i, 2);
        glUniform1i(glGetUniformLocation(MapGraphicsHandler::mTerrainProgram, "inBorder"), 1);
        for(int i = 0; i < mTerrain.mPlates.size(); i+=4) glDrawArrays(GL_LINE_STRIP, i, 4);
        glBindVertexArray(0);
        
        glUseProgram(0);
        
    }

    for(auto building : mBuildings){
        glm::mat4 modelTransform = v * glm::translate(glm::mat4(1.0f), glm::vec3((cx * 512) + building.x, cz + building.y, (cy * 512) + building.z));
        if(MapGraphicsHandler::mLoadedModels[building.mModelID] != nullptr) MapGraphicsHandler::mLoadedModels[building.mModelID]->Render(modelTransform, building.mPickID);
    }

}

Building* MapChunk::Select(uint32_t id){
    //std::cout << "Selecting building in chunk ID " << mID << std::endl;
    for(int i = 0; i < mBuildings.size(); i++){
        if(id != 0 && id == mBuildings[i].mPickID){
            return &mBuildings[i];
        }
    }
    return nullptr;
}

MapChunk::MapChunk(bStream::CStream& stream, std::string gameCode){
    uint32_t attributesSize = stream.readUInt32();
    uint32_t buildingsSize = stream.readUInt32();
    uint32_t modelSize = stream.readUInt32();
    uint32_t bdhcSize = stream.readUInt32();

    mBuildings = std::vector<Building>();

    uint32_t bgmPlateSize = 0x00000000;

    if(gameCode == "EGPI"){
        uint16_t bgSig = stream.readUInt16();
        uint16_t bgDataLen = stream.readUInt16();
        bgmPlateSize = bgDataLen + 0x04;
        stream.skip(bgDataLen);
    }

    stream.seek(bgmPlateSize + 0x10);
    for(int i = 0; i < 1024; i++){
        mTileAttributes[i].first = stream.readUInt8();
        mTileAttributes[i].second = stream.readUInt8();
    }

    stream.seek(bgmPlateSize + attributesSize + 0x10);
    while(stream.tell() < bgmPlateSize + attributesSize + buildingsSize + 0x10){
        Building b;
        b.mModelID = stream.readUInt32();
        b.x = Palkia::fixed(stream.readInt32());
        b.y = Palkia::fixed(stream.readInt32());
        b.z = Palkia::fixed(stream.readInt32());
        b.rx = Palkia::fixed(stream.readInt32());
        b.ry = Palkia::fixed(stream.readInt32());
        b.rz = Palkia::fixed(stream.readInt32());
        b.l = Palkia::fixed(stream.readUInt32());
        b.w = Palkia::fixed(stream.readUInt32());
        b.h = Palkia::fixed(stream.readUInt32());
        b.unk1 = stream.readUInt32();
        b.unk2 = stream.readUInt32();

        b.mPickID = GetID();
        mBuildings.push_back(b);
    }


    stream.seek(bgmPlateSize + attributesSize + buildingsSize + 0x10);
    // read model buffer into memory so we can load this as and when we need to!
    mModelData = {};
    mModelData.resize(modelSize);
    stream.readBytesTo(mModelData.data(), modelSize);

    // TODO: figure out bdhc stuff!
    mBDHCData = {};
    stream.seek(bgmPlateSize + attributesSize + buildingsSize + modelSize + 0x10);
    
    {
        stream.skip(4);
        uint16_t pointCount = stream.readUInt16();
        uint16_t normalCount = stream.readUInt16();
        uint16_t constCount = stream.readUInt16();
        uint16_t plateCount = stream.readUInt16();
        uint16_t stripsCount = stream.readUInt16();
        uint16_t accessListCount = stream.readUInt16();

        std::vector<glm::vec2> points(pointCount);
        for(int i = 0; i < pointCount; i++){
            points[i] = {
              Palkia::fixed(stream.readInt32()),
              Palkia::fixed(stream.readInt32())
            };
            std::cout << "[Cresselia|BDHC]: Read BDHC Point {" << points[i].x << ", " << points[i].y << "}" << std::endl;
        }

        std::vector<glm::vec3> normals(normalCount);
        for(int i = 0; i < normalCount; i++){
            normals[i] = {
              Palkia::fixed(stream.readInt32()),
              Palkia::fixed(stream.readInt32()),
              Palkia::fixed(stream.readInt32())
            };
        }

        std::vector<float> constants(constCount);
        for(int i = 0; i < constCount; i++){
            constants[i] = Palkia::fixed(stream.readInt32());
        }

        std::cout << "[Cresselia|BDHC]: Reading Plates, Count " << plateCount << std::endl;
        mTerrain.mPlates.resize(plateCount);
        for(int i = 0; i < plateCount; i++){
            mTerrain.mPlates[i].mTopLeft = points[stream.readUInt16()];
            mTerrain.mPlates[i].mBottomRight = points[stream.readUInt16()];
            mTerrain.mPlates[i].mNormal = normals[stream.readUInt16()];
            mTerrain.mPlates[i].mConst = constants[stream.readUInt16()];
        }

        mTerrain.mStrips.resize(stripsCount);
        for(int i = 0; i < stripsCount; i++){
            mTerrain.mStrips[i].mScanline = Palkia::fixed(stream.readUInt32());
            mTerrain.mStrips[i].mStripSize = stream.readUInt16();
            mTerrain.mStrips[i].mStripStart = stream.readUInt16();
        }

        mTerrain.mPlateGroups.resize(accessListCount);
        for(int i = 0; i < accessListCount; i++){
            mTerrain.mPlateGroups[i] = stream.readUInt16();
        }
        
    }
}

void MapChunk::Save(std::shared_ptr<Palkia::Nitro::Archive> archive){
    uint32_t dataSize = (mTileAttributes.size() * 2) + (0x30 * mBuildings.size()) + mModelData.size() + mBDHCData.size();
    bStream::CMemoryStream stream(dataSize, bStream::Endianess::Little, bStream::OpenMode::Out);

    //std::cout << "Saving Chunk ID " << mID << std::endl;

    stream.writeUInt32(mTileAttributes.size() * 2);
    stream.writeUInt32(0x30 * mBuildings.size());
    stream.writeUInt32(mModelData.size());
    stream.writeUInt32(mBDHCData.size());

    for(int i = 0; i < 1024; i++){
        stream.writeUInt8(mTileAttributes[i].first);
        stream.writeUInt8(mTileAttributes[i].second);
    }

    for(auto building : mBuildings){
        stream.writeUInt32(building.mModelID);

        stream.writeUInt32((uint32_t)(building.x * (1 << 12)));
        stream.writeUInt32((uint32_t)(building.y * (1 << 12)));
        stream.writeUInt32((uint32_t)(building.z * (1 << 12)));

        stream.writeUInt32((uint32_t)(building.rx * (1 << 12)));
        stream.writeUInt32((uint32_t)(building.ry * (1 << 12)));
        stream.writeUInt32((uint32_t)(building.rz * (1 << 12)));

        stream.writeUInt32((uint32_t)(building.l * (1 << 12)));
        stream.writeUInt32((uint32_t)(building.w * (1 << 12)));
        stream.writeUInt32((uint32_t)(building.h * (1 << 12)));

        stream.writeUInt32(building.unk1);
        stream.writeUInt32(building.unk2);
    }

    stream.writeBytes(mModelData.data(), mModelData.size());
    stream.writeBytes(mBDHCData.data(), mBDHCData.size());

    archive->GetFileByIndex(mID)->SetData(stream.getBuffer(), stream.getSize());
}

void MapChunk::ImportChunkNSBMD(std::string path){
    mModelData.clear();

    bStream::CFileStream model(path, bStream::Endianess::Little, bStream::OpenMode::In);

    mModelData.resize(model.getSize());
    model.readBytesTo(mModelData.data(), mModelData.size());
}

void MapChunk::ExportChunkNSBMD(std::string path){
    bStream::CFileStream model(path, bStream::Endianess::Little, bStream::OpenMode::Out);
    model.writeBytes(mModelData.data(), mModelData.size());
}

MapChunk::MapChunk(){}
MapChunk::~MapChunk(){
    if(mCollisionTextures[0] != 0xFFFFFFFF){
        glDeleteTextures(2, mCollisionTextures);
    }

    if(mTerrainVAO != 0){
        glDeleteVertexArrays(1, &mTerrainVAO);
    }
    if(mTerrainVBO == 0){
        glDeleteBuffers(1, &mTerrainVBO);
    }
}
