#include <algorithm>
#include <cstdint>
#include <cstring>
#include <format>
#include <iostream>
#include <memory>
#include <imgui.h>
#include "GameConfig.hpp"
#include "IconsLucide.h"
#include "ImGuizmo.h"
#include "Map/Chunk.hpp"
#include "Map/Event.hpp"
#include "Map/Matrix.hpp"
#include "NDS/System/Archive.hpp"
#include "NDS/System/FileSystem.hpp"
#include "NDS/System/Rom.hpp"
#include "UPointSpriteManager.hpp"
#include "Util.hpp"
#include "bstream/bstream.h"

#include "ui/ChunkPanel.hpp"
#include "glm/ext/matrix_transform.hpp"
#include "glm/ext/vector_float2.hpp"
#include "ui/MatrixPanel.hpp"
#include "ui/HeaderPanel.hpp"
#include "GameResources.hpp"
#include "imgui_internal.h"
#include <glad/glad.h>
#include <sys/ioctl.h>
#include <vector>
#include "util/EventGFX.hpp"
#include "Map/Area.hpp"

namespace ChunkPanel {

// Rendering surface
uint32_t FBO, RBO, ViewTex, PickTex;

float PrevWinWidth { -1.0f };
float PrevWinHeight { -1.0f };

glm::vec2 QueuedCameraPosition { 0.0f, 0.0f };

bool inPermsMode { false };

// LandData arc from ROM
std::shared_ptr<Palkia::Nitro::Archive> LandDataArchive { nullptr };
std::shared_ptr<Palkia::Nitro::File> LandDataArchiveFile { nullptr };

std::shared_ptr<Palkia::Nitro::Archive> AreaDataArchive { nullptr };
std::shared_ptr<Palkia::Nitro::File> AreaDataArchiveFile { nullptr };

std::shared_ptr<Palkia::Nitro::Archive> BuildModelArchive { nullptr };
std::shared_ptr<Palkia::Nitro::File> BuildModelArchiveFile { nullptr };

std::shared_ptr<Palkia::Nitro::Archive> MapTexArchive { nullptr };
std::shared_ptr<Palkia::Nitro::File> MapTexArchiveFile { nullptr };

std::shared_ptr<Palkia::Nitro::Archive> OverworldArchive { nullptr };
std::shared_ptr<Palkia::Nitro::File> OverworldArchiveFile { nullptr };

// Current Area/Headers Loaded
Area CurrentMapArea { };
uint8_t CurrentAreaID { 0xFF };
Building* CurrentBuilding { nullptr };
std::map<uint16_t, MapChunk> CurrentMapChunks {};
std::map<uint16_t, EventData> CurrentMapEvents {};

uint8_t SubMatrixRect[4] { 0, 0, 0, 0 };

int PermsOverlayScale { 8 };

// Minimap
uint32_t PermsMinimapTex { 0xFFFFFFFF };
ImVec2 MiniMapSize = {32, 32};
ImVec2 MiniMapOffset = {0, 0};
float MiniMapZoomFactor = 8.0f;
ImVec4 MiniMapPrevTileClick { -1, -1, -1, -1 };

CPointSpriteManager OverworldRenderer;

bool InitChunkPanel(std::unique_ptr<Palkia::Nitro::Rom>& rom, const GameConfig& config){
    glGenFramebuffers(1, &FBO);
    glBindFramebuffer(GL_FRAMEBUFFER, FBO);

    glGenRenderbuffers(1, &RBO);
    glBindRenderbuffer(GL_RENDERBUFFER, RBO);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, 1280, 720);

    glGenTextures(1, &ViewTex);
    glGenTextures(1, &PickTex);

    glBindTexture(GL_TEXTURE_2D, ViewTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1280, 720, 0, GL_RGB, GL_UNSIGNED_BYTE, nullptr);

    glBindTexture(GL_TEXTURE_2D, PickTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R32UI, 1280, 720, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);

    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ViewTex, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, PickTex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, RBO);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);


    glGenTextures(1, &PermsMinimapTex);
    glBindTexture(GL_TEXTURE_2D, PermsMinimapTex);
    uint32_t* empty = new uint32_t[1024];
    memset(empty, 0, 4096);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, empty);
    delete[] empty;
    
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    MapGraphicsHandler::InitShaders();
    
    // Load some archives that we need
    {
        AreaDataArchiveFile = rom->GetFile(config.mAreaDataPath);
        if(AreaDataArchiveFile == nullptr) {
            return false;
        }
        
        bStream::CMemoryStream areaData(AreaDataArchiveFile->GetData(), AreaDataArchiveFile->GetSize(), bStream::Endianess::Little, bStream::OpenMode::In);
        AreaDataArchive = std::make_shared<Palkia::Nitro::Archive>(areaData);


        LandDataArchiveFile = rom->GetFile(config.mLandDataPath);
        if(LandDataArchiveFile == nullptr) {
            return false;
        }
        
        bStream::CMemoryStream landData(LandDataArchiveFile->GetData(), LandDataArchiveFile->GetSize(), bStream::Endianess::Little, bStream::OpenMode::In);
        LandDataArchive = std::make_shared<Palkia::Nitro::Archive>(landData);

        BuildModelArchiveFile = rom->GetFile(config.mBuildModelPath);
        if(BuildModelArchiveFile == nullptr) {
            return false;
        }
        
        bStream::CMemoryStream buildModelData(BuildModelArchiveFile->GetData(), BuildModelArchiveFile->GetSize(), bStream::Endianess::Little, bStream::OpenMode::In);
        BuildModelArchive = std::make_shared<Palkia::Nitro::Archive>(buildModelData);

        MapTexArchiveFile = rom->GetFile(config.mMapTexSetPath);
        if(MapTexArchiveFile == nullptr) {
            return false;
        }
        
        bStream::CMemoryStream mapTexData(MapTexArchiveFile->GetData(), MapTexArchiveFile->GetSize(), bStream::Endianess::Little, bStream::OpenMode::In);
        MapTexArchive = std::make_shared<Palkia::Nitro::Archive>(mapTexData);

        OverworldArchiveFile = rom->GetFile(config.mZoneEventPath);
        if(OverworldArchiveFile == nullptr) {
            return false;
        }
        
        bStream::CMemoryStream eventData(OverworldArchiveFile->GetData(), OverworldArchiveFile->GetSize(), bStream::Endianess::Little, bStream::OpenMode::In);
        OverworldArchive = std::make_shared<Palkia::Nitro::Archive>(eventData);

        std::shared_ptr<Palkia::Nitro::File> moveModelFile = rom->GetFile(config.mMoveModel);
        if(moveModelFile == nullptr) {
            return false;
        }
        
        bStream::CMemoryStream moveModelData(moveModelFile->GetData(), moveModelFile->GetSize(), bStream::Endianess::Little, bStream::OpenMode::In);
        Palkia::Nitro::Archive moveModelArchive(moveModelData);
        
        InitEventSprites(moveModelArchive, OverworldRenderer);
    }
    
    return true;
}

void GeneratePermsMinimap(){
    std::vector<MatrixEntry>& entries = MatrixPanel::CurrentMatrix.GetEntries();

    // Don't really need to be reallocing texture each time but weh
    int subMatrixWidth = (SubMatrixRect[2] - SubMatrixRect[0]) + 1;
    int subMatrixHeight = (SubMatrixRect[3] - SubMatrixRect[1]) + 1;

    // Generate clear texture
    uint32_t* empty = new uint32_t[1024*1024*subMatrixWidth*subMatrixHeight];
    memset(empty, 0, 4096*subMatrixWidth*subMatrixHeight);

    glBindTexture(GL_TEXTURE_2D, PermsMinimapTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32*subMatrixWidth, 32*subMatrixHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, empty);

    delete[] empty;

    for(uint8_t y = SubMatrixRect[1]; y <= SubMatrixRect[3]; y++){
        for(uint8_t x = SubMatrixRect[0]; x <= SubMatrixRect[2]; x++){
            MatrixEntry entry = entries[(y * MatrixPanel::CurrentMatrix.GetWidth()) + x];
            uint16_t cellHeader = entry.mHeader;

            if(cellHeader == 0xFFFF) cellHeader = MapHeaderPanel::SelectedHeaderIndex;
            
            if(entry.mChunk == 0xFFFF || MapHeaderPanel::Headers[cellHeader].mAreaID != CurrentAreaID
                || MapHeaderPanel::Headers[cellHeader].mPlaceNameID != MapHeaderPanel::Headers[MapHeaderPanel::SelectedHeaderIndex].mPlaceNameID) continue;

            glCopyImageSubData(CurrentMapChunks[entry.mChunk].GetPermsImage(), GL_TEXTURE_2D, 0, 0, 0, 0, PermsMinimapTex, GL_TEXTURE_2D, 0, (x - SubMatrixRect[0]) * 32, (y - SubMatrixRect[1]) * 32, 0, 32, 32, 1);
        }
    }

    MiniMapSize = { (32.0f * subMatrixWidth ), (32.0f * subMatrixHeight) };
}

void DrawPanel(USceneCamera& camera){
    ImVec2 winSize = ImGui::GetContentRegionAvail();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {7.f, 7.f});
    ImGui::BeginChild("##chunkPanel", ImGui::GetContentRegionAvail(), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {8, 8});
    ImGui::BeginChild("##chunkControls", { winSize.x * 0.175f, winSize.y * 0.96f }, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_FrameStyle);
    if(ImGui::Button("Toggle Collision Editing", {-1, 30})){
        inPermsMode = !inPermsMode;
        CurrentBuilding = nullptr;
    }
    
    ImGui::EndChild();
    ImGui::PopStyleVar(1);

    ImGui::SameLine();

    winSize = ImGui::GetContentRegionAvail();
    winSize.x -= 5.f;
    winSize.y -= 2.5f;
    ImGui::SetCursorPosY(ImGui::GetCursorPosY()+2.f);
    ImVec2 cursorPos = ImGui::GetCursorScreenPos();
    
    if(QueuedCameraPosition.x != 0.0f && QueuedCameraPosition.y != 0.0f){
        camera.SetPosition(QueuedCameraPosition);
        QueuedCameraPosition = { 0.0f, 0.0f };
    }
    
    glBindFramebuffer(GL_FRAMEBUFFER, FBO);
    
    if(winSize.x != PrevWinWidth || winSize.y != PrevWinHeight){
        glDeleteTextures(1, &ViewTex);
        glDeleteTextures(1, &PickTex);
        glDeleteRenderbuffers(1, &RBO);

        glGenRenderbuffers(1, &RBO);
        glBindRenderbuffer(GL_RENDERBUFFER, RBO);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, (uint32_t)winSize.x, (uint32_t)winSize.y);

        glGenTextures(1, &ViewTex);
        glGenTextures(1, &PickTex);

        glBindTexture(GL_TEXTURE_2D, ViewTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (uint32_t)winSize.x, (uint32_t)winSize.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

        glBindTexture(GL_TEXTURE_2D, PickTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R32UI, (uint32_t)winSize.x, (uint32_t)winSize.y, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ViewTex, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, PickTex, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, RBO);

        GLenum attachments[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
        glDrawBuffers(2, attachments);
    
    }
    
    glViewport(0, 0, (uint32_t)winSize.x, (uint32_t)winSize.y);
    
    glClearColor(0.19f, 0.19f, 0.19f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    
    int32_t unused = 0;
    glClearTexImage(PickTex, 0, GL_RED_INTEGER, GL_INT, &unused);
    
    PrevWinWidth = winSize.x;
    PrevWinHeight = winSize.y;
    
    glm::mat4 projection, view;
    projection = camera.GetProjectionMatrix();
    view = camera.GetViewMatrix();
    
    // Render Models
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);

    std::vector<MatrixEntry>& entries = MatrixPanel::CurrentMatrix.GetEntries();

    for(uint8_t y = 0; y < MatrixPanel::CurrentMatrix.GetHeight(); y++){
        for(uint8_t x = 0; x < MatrixPanel::CurrentMatrix.GetWidth(); x++){
            MatrixEntry entry = entries[(y * MatrixPanel::CurrentMatrix.GetWidth()) + x];
            uint16_t cellHeader = entry.mHeader;

            if(cellHeader == 0xFFFF){
                cellHeader = MapHeaderPanel::SelectedHeaderIndex;
            }
            
            if(entry.mChunk == 0xFFFF || cellHeader == 0xFFFF 
                || MapHeaderPanel::Headers[cellHeader].mAreaID != CurrentAreaID
                || MapHeaderPanel::Headers[cellHeader].mPlaceNameID != MapHeaderPanel::Headers[MapHeaderPanel::SelectedHeaderIndex].mPlaceNameID) continue;
            CurrentMapChunks[entry.mChunk].Draw(x, y, entry.mHeight*8, projection * view, inPermsMode, PermsOverlayScale);
        }        
    }

    OverworldRenderer.Draw(&camera);
    
    cursorPos = ImGui::GetCursorScreenPos();
    ImVec2 frameSize = {ImGui::GetStyle().WindowBorderSize, ImGui::GetStyle().WindowBorderSize};
    ImGui::GetWindowDrawList()->AddRectFilled(cursorPos - frameSize, cursorPos + winSize + frameSize, ImColor(ImGui::GetStyle().Colors[ImGuiCol_Border]), 2.0f);
    ImGui::GetWindowDrawList()->AddRectFilledMultiColor(cursorPos, cursorPos + winSize, 0xFF303030, 0xFF303030, 0xFF202020, 0xFF202020);
    ImGui::Image(static_cast<uintptr_t>(ViewTex), { winSize.x, winSize.y }, {0.0f, 1.0f}, {1.0f, 0.0f});
    
    if(ImGui::IsItemClicked(0) && !ImGuizmo::IsOver()){
        ImVec2 mousePos = ImGui::GetMousePos();

        ImVec2 pickPos = {
            mousePos.x - cursorPos.x,
            winSize.y - (mousePos.y - cursorPos.y)
        };

        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadBuffer(GL_COLOR_ATTACHMENT1);
        uint32_t id = 0xFFFFFFFF;
        glReadPixels(static_cast<GLint>(pickPos.x), static_cast<GLint>(pickPos.y), 1, 1, GL_RED_INTEGER, GL_UNSIGNED_INT, (void*)&id);
        if(inPermsMode && id != 0xFFFFFFFF){
            uint chunkid = id >> 16;
            uint tileid = id & 0xFFFF;

            if(tileid >= 0 && tileid < 1024){
                if(CurrentMapChunks[chunkid].mTileAttributes[tileid].second == 0x00){
                    CurrentMapChunks[chunkid].mTileAttributes[tileid].second = 0x80;
                } else {
                    CurrentMapChunks[chunkid].mTileAttributes[tileid].second = 0x00;
                }
            }
            CurrentMapChunks[chunkid].GeneratePermsTextures();
            GeneratePermsMinimap();
        } else if(id != 0 && id != 0xFFFFFFFF) {
            for(auto& [chunkID, chunk] : CurrentMapChunks){
                for(auto& building : chunk.GetBuildings()){
                    if(building.mPickID == id){
                        CurrentBuilding = &building;
                    }
                }
            }
        }
    }
    
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    if(inPermsMode){
        ImVec2 title = { 0, (ImGui::CalcTextSize("Tile Attribute Overview") + (ImGui::GetStyle().FramePadding * 2)).y };
        ImVec2 imgPos = (cursorPos + winSize) - ImVec2(275, 275) - title;
        
        ImVec4 borderColor = ImGui::GetStyle().Colors[ImGuiCol_Border];
        ImGui::GetWindowDrawList()->AddRectFilled(imgPos - (frameSize * 3), imgPos + ImVec2(256, 256) + (frameSize * 3) + title, ImColor(borderColor.x, borderColor.y, borderColor.z, 1.0f), 2.0f);
        ImGui::GetWindowDrawList()->AddText(imgPos - (frameSize * 3) + ImGui::GetStyle().FramePadding, ImColor(ImGui::GetStyle().Colors[ImGuiCol_Text]), "Tile Attribute Overview");
        ImGui::GetWindowDrawList()->AddRectFilled(imgPos + title, imgPos + ImVec2(256, 256) + title, ImColor(ImGui::GetStyle().Colors[ImGuiCol_ChildBg]), 2.0f);
        ImGui::GetWindowDrawList()->AddCallback(ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest);
        ImGui::GetWindowDrawList()->PushClipRect(imgPos + title, imgPos + ImVec2(256,256) + title);
        ImGui::GetWindowDrawList()->AddImage(static_cast<uintptr_t>(PermsMinimapTex), imgPos + MiniMapOffset, imgPos + (MiniMapSize * MiniMapZoomFactor) + MiniMapOffset, {0,0}, {1.0f, 1.0f});
        ImGui::GetWindowDrawList()->PopClipRect();
        
        if(ImGui::IsMouseHoveringRect(imgPos, imgPos + ImVec2(256,256))){
            if(ImGui::IsKeyChordPressed(ImGuiKey_R | ImGuiMod_Ctrl)){
                MiniMapZoomFactor = 8.0f;
                MiniMapOffset = {0,0};
            }
            float scrollDeltaY = ImGui::GetIO().MouseWheel;
            if(scrollDeltaY != 0.0f && (MiniMapZoomFactor + scrollDeltaY) > -20.0f && (MiniMapZoomFactor + scrollDeltaY) < 20.0f){
                MiniMapZoomFactor += scrollDeltaY*2.0f;
            }

            if(ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 2.0f)){
                ImVec2 drag = ImGui::GetMouseDragDelta(ImGuiMouseButton_Middle);

                MiniMapOffset += drag;
                ImGui::ResetMouseDragDelta(ImGuiMouseButton_Middle);
            }
        
            if(ImGui::IsMouseDown(ImGuiMouseButton_Left)){
                ImVec2 mousePos = (ImGui::GetMousePos() - (imgPos + MiniMapOffset)) / MiniMapZoomFactor;
                ImVec2 tileCoords = { fmod(mousePos.x, 32.0f), fmod(mousePos.y, 32.0f)};
                ImVec2 chunkMatrixCoords = (mousePos / 32) + ImVec2(SubMatrixRect[0], SubMatrixRect[1]);
                
                ImVec4 CurrentMapTileClick = { glm::floor(tileCoords.x), glm::floor(tileCoords.y), glm::floor(chunkMatrixCoords.x), glm::floor(chunkMatrixCoords.y) }; 
                if(CurrentMapTileClick != MiniMapPrevTileClick){
                    MiniMapPrevTileClick = CurrentMapTileClick;
        
                    uint16_t chunk = MatrixPanel::CurrentMatrix.GetEntries()[static_cast<int>((glm::floor(chunkMatrixCoords.y) * MatrixPanel::CurrentMatrix.GetWidth()) + glm::floor(chunkMatrixCoords.x))].mChunk;
        
                    std::cout << "[Cresselia|ChunkPanel]: Loaded Chunks: [ ";
                    for(auto& [k,c] : CurrentMapChunks) std::cout << k << " ";
                    std::cout << "]" << std::endl;
        
                    std::cout << "[Cresselia|ChunkPanel]: Current Chunk Region: [" << std::endl << "[Cresselia|ChunkPanel]:     ";
                    for(uint8_t y = SubMatrixRect[1]; y <= SubMatrixRect[3]; y++){
                        for(uint8_t x = SubMatrixRect[0]; x <= SubMatrixRect[2]; x++){
                            MatrixEntry entry = entries[(y * MatrixPanel::CurrentMatrix.GetWidth()) + x];
                            std::cout << entry.mChunk << ", ";
                        }
                        std::cout << std::endl << (y != SubMatrixRect[3] ? "[Cresselia|ChunkPanel]:     " : "");
                    }
                    std::cout << "[Cresselia|ChunkPanel]: ]" << std::endl;
                    
                    std::cout << "[Cresselia|ChunkPanel]: Local Chunk Coords of Mouse on Minimap are [" << tileCoords.x << ", " << tileCoords.y << "] -> " << static_cast<int>(glm::floor(tileCoords.y)) * 32 + static_cast<int>(glm::floor(tileCoords.x)) << std::endl;
                    std::cout << "[Cresselia|ChunkPanel]: Global Chunk Coords of Mouse on Minimap are [" << glm::floor(chunkMatrixCoords.x) << ", " << glm::floor(chunkMatrixCoords.y) << "]" << " [" << chunk << "]" <<  std::endl;
                    
                    if(CurrentMapChunks.contains(chunk)){
                        uint8_t v = CurrentMapChunks[chunk].mTileAttributes[static_cast<int>(glm::floor(tileCoords.y)) * 32 + static_cast<int>(glm::floor(tileCoords.x))].second;
                        CurrentMapChunks[chunk].mTileAttributes[static_cast<int>(glm::floor(tileCoords.y)) * 32 + static_cast<int>(glm::floor(tileCoords.x))].second = (v == 0x80 ? 0x00 : 0x80);
                        CurrentMapChunks[chunk].GeneratePermsTextures();
                        GeneratePermsMinimap();
                    } else {
                        std::cout << "[Cresselia|ChunkPanel]: Couldnt Find Chunk " << chunkMatrixCoords.x << ", " << chunkMatrixCoords.y << " [" << chunk << "]" << std::endl;
                    }
                }
            }
        }
    }
    
    ImGui::EndChild();
    ImGui::PopStyleVar();

    if(!inPermsMode){
        ImGuizmo::BeginFrame();
        ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
        ImGuizmo::SetRect(cursorPos.x, cursorPos.y, winSize.x, winSize.y);

        if(CurrentBuilding != nullptr){
            // todo: draw matrix
        }
    } 
}

void SetChunkData(uint8_t areaID, uint16_t header, const GameConfig& config){
    CurrentMapArea = {};
    CurrentMapChunks.clear();
    CurrentBuilding = nullptr;
    CurrentAreaID = areaID;
    
    {
        std::shared_ptr<Palkia::Nitro::File> areaFile = AreaDataArchive->GetFileByIndex(areaID);
        bStream::CMemoryStream areaFileStream(areaFile->GetData(), areaFile->GetSize(), bStream::Endianess::Little, bStream::OpenMode::In);
        CurrentMapArea = Area(areaFileStream, false); // needs to take game config info

        // setup rendering
        std::vector<CPointSprite> sprites;
            
        std::vector<MatrixEntry>& entries = MatrixPanel::CurrentMatrix.GetEntries();

        uint8_t subMatMinX = MatrixPanel::CurrentMatrix.GetWidth();
        uint8_t subMatMinY = MatrixPanel::CurrentMatrix.GetHeight();
        uint8_t subMatMaxX = 0;
        uint8_t subMatMaxY = 0;
        
        PermsOverlayScale = 8;
        QueuedCameraPosition = {256, 512};
        bool isIndoors = true;
        for(uint8_t y = 0; y < MatrixPanel::CurrentMatrix.GetHeight(); y++){
            for(uint8_t x = 0; x < MatrixPanel::CurrentMatrix.GetWidth(); x++){
                MatrixEntry entry = entries[(y * MatrixPanel::CurrentMatrix.GetWidth()) + x];
                uint16_t cellHeader = entry.mHeader;

                if(cellHeader == header){
                    QueuedCameraPosition = {x * 512, ((y+1) * 512)};
                    isIndoors = false;
                }

                if(cellHeader == 0xFFFF){
                    cellHeader = header;
                }
                
                if(entry.mChunk == 0xFFFF || MapHeaderPanel::Headers[cellHeader].mAreaID != areaID
                    || MapHeaderPanel::Headers[cellHeader].mPlaceNameID != MapHeaderPanel::Headers[MapHeaderPanel::SelectedHeaderIndex].mPlaceNameID) continue;
                
                subMatMinX = std::min(x, subMatMinX);
                subMatMinY = std::min(y, subMatMinY);
                subMatMaxX = std::max(x, subMatMaxX);
                subMatMaxY = std::max(y, subMatMaxY);
                
                std::shared_ptr<Palkia::Nitro::File> chunkFile = LandDataArchive->GetFileByIndex(entry.mChunk);
                bStream::CMemoryStream chunkStream(chunkFile->GetData(), chunkFile->GetSize(), bStream::Endianess::Little, bStream::OpenMode::In);
                CurrentMapChunks[entry.mChunk] = MapChunk(chunkStream, config.mGameCode);
                CurrentMapChunks[entry.mChunk].mID = entry.mChunk;
                CurrentMapChunks[entry.mChunk].LoadGraphics(MapTexArchive->GetFileByIndex(CurrentMapArea.mMapTileset), BuildModelArchive);

                if(!CurrentMapEvents.contains(cellHeader)){
                    std::shared_ptr<Palkia::Nitro::File> eventsFile = OverworldArchive->GetFileByIndex(MapHeaderPanel::Headers[MapHeaderPanel::SelectedHeaderIndex].mEventDataID);
                    CurrentMapEvents[cellHeader] = LoadEvents(eventsFile);
                    // TODO: have the sprite 'batch' be per header -> Each header's associated event file has a vector, faster updating
                    for(auto& overworld : CurrentMapEvents[cellHeader].overworldEvents){
                        sprites.push_back({
                            { (overworld.x * 16) - 256 + 8, Palkia::fixed(overworld.z) + (entry.mHeight * 16) + 8, ((overworld.y) * 16) - 256 + 8 },
                            32000,
                            EventGFXMap[overworld.overlayID],
                            1,
                            static_cast<int32_t>(overworld.id)
                        });
                    }
                }

                // Load Events and Setup Rendering
            }        
        }

        if(isIndoors){
            PermsOverlayScale = 16;
        }
        
        SubMatrixRect[0] = subMatMinX;
        SubMatrixRect[1] = subMatMinY;
        SubMatrixRect[2] = subMatMaxX;
        SubMatrixRect[3] = subMatMaxY;

        GeneratePermsMinimap();
        OverworldRenderer.UpdateData(sprites);
    }
}

void Cleanup(){
    MapGraphicsHandler::Cleanup();
    
    glDeleteFramebuffers(1, &FBO);
    glDeleteRenderbuffers(1, &RBO);
    glDeleteTextures(1, &ViewTex);
    glDeleteTextures(1, &PickTex);
    glDeleteTextures(1, &PermsMinimapTex);
}

}