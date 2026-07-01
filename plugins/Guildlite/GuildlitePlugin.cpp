#include "GuildlitePlugin.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/ChatMgr.h>
#include <GWCA/Managers/RenderMgr.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/Utilities/Hook.h>

#include <Utils/GuiUtils.h>
#include <MinHook.h>

#include <d3d9.h>
#include <fstream>
#include <vector>

namespace {
    bool enable_extraction = false;
    bool do_snapshot = false;
    std::ofstream obj_file;
    uint32_t vertex_offset_accumulator = 1; // OBJ indices are 1-based and cumulative

    // Original function pointer
    typedef HRESULT(__stdcall* DrawIndexedPrimitive_t)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
    DrawIndexedPrimitive_t original_DrawIndexedPrimitive = nullptr;

    HRESULT __stdcall DrawIndexedPrimitive_Hook(IDirect3DDevice9* device, D3DPRIMITIVETYPE Type, INT BaseVertexIndex, UINT MinVertexIndex, UINT NumVertices, UINT startIndex, UINT primCount) {
        if (do_snapshot && Type == D3DPT_TRIANGLELIST && NumVertices > 0 && primCount > 0) {
            IDirect3DVertexBuffer9* vStream = nullptr;
            UINT offset = 0, stride = 0;
            if (SUCCEEDED(device->GetStreamSource(0, &vStream, &offset, &stride)) && vStream) {
                IDirect3DIndexBuffer9* iStream = nullptr;
                if (SUCCEEDED(device->GetIndices(&iStream)) && iStream) {
                    
                    D3DVERTEXBUFFER_DESC vDesc;
                    vStream->GetDesc(&vDesc);
                    D3DINDEXBUFFER_DESC iDesc;
                    iStream->GetDesc(&iDesc);

                    void* vData = nullptr;
                    void* iData = nullptr;
                    
                    if (SUCCEEDED(vStream->Lock(offset, 0, &vData, D3DLOCK_READONLY)) && 
                        SUCCEEDED(iStream->Lock(0, 0, &iData, D3DLOCK_READONLY))) {
                        
                        // Write vertices (assuming position is at the start of the stride, usually D3DXVECTOR3)
                        char* verts = (char*)vData;
                        for (UINT i = 0; i < NumVertices; ++i) {
                            float* pos = (float*)(verts + (i * stride));
                            obj_file << "v " << pos[0] << " " << pos[1] << " " << pos[2] << "\n";
                        }

                        // Write faces (assuming 16-bit indices)
                        if (iDesc.Format == D3DFMT_INDEX16) {
                            uint16_t* indices = (uint16_t*)iData + startIndex;
                            for (UINT i = 0; i < primCount; ++i) {
                                obj_file << "f " 
                                         << (indices[i * 3 + 0] + vertex_offset_accumulator) << " "
                                         << (indices[i * 3 + 1] + vertex_offset_accumulator) << " "
                                         << (indices[i * 3 + 2] + vertex_offset_accumulator) << "\n";
                            }
                        }

                        vertex_offset_accumulator += NumVertices;
                        
                        iStream->Unlock();
                        vStream->Unlock();
                    }
                    iStream->Release();
                }
                vStream->Release();
            }
        }
        return original_DrawIndexedPrimitive(device, Type, BaseVertexIndex, MinVertexIndex, NumVertices, startIndex, primCount);
    }
}

DLLAPI ToolboxPlugin* ToolboxPluginInstance()
{
    static GuildlitePlugin instance;
    return &instance;
}

void GuildlitePlugin::DrawSettings()
{
    if (!toolbox_handle) return;
    ImGui::Checkbox("Enable model extraction", &enable_extraction);
}

void GuildlitePlugin::LoadSettings(const wchar_t* folder)
{
    ToolboxPlugin::LoadSettings(folder);
    LoadSetting("enable_extraction", enable_extraction);
}

void GuildlitePlugin::SaveSettings(const wchar_t* folder)
{
    SaveSetting("enable_extraction", enable_extraction);
    ToolboxPlugin::SaveSettings(folder);
}

void GuildlitePlugin::Initialize(ImGuiContext* ctx, const ImGuiAllocFns allocator_fns, const HMODULE toolbox_dll)
{
    ToolboxPlugin::Initialize(ctx, allocator_fns, toolbox_dll);
    
    // Setup DirectX hook for DrawIndexedPrimitive (Index 82 in vtable)
    IDirect3DDevice9* device = GW::Render::GetDevice();
    if (device) {
        void** vtable = *(void***)device;
        MH_CreateHook(vtable[82], (void*)DrawIndexedPrimitive_Hook, (void**)&original_DrawIndexedPrimitive);
        MH_EnableHook(vtable[82]);
    }
}

void GuildlitePlugin::SignalTerminate()
{
    ToolboxPlugin::SignalTerminate();
    if (original_DrawIndexedPrimitive) {
        MH_DisableHook((void*)original_DrawIndexedPrimitive);
        // Note: MinHook cleanup is usually handled globally by GWToolbox, but we could remove it here if needed.
    }
}

bool GuildlitePlugin::CanTerminate() {
    return true;
}

void GuildlitePlugin::Draw(IDirect3DDevice9*)
{
    // Handle the end of a snapshot frame
    if (do_snapshot) {
        do_snapshot = false;
        obj_file.close();
        GW::Chat::WriteChat(GW::Chat::CHANNEL_GWCA1, L"Guildlite: Snapshot saved to C:\\guildlite_snapshot.obj");
    }

    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) return;
    if (!enable_extraction) return;

    if (ImGui::Begin(Name(), GetVisiblePtr(), ImGuiWindowFlags_None)) {
        ImGui::Text("Guildlite Model Extractor");
        ImGui::Separator();
        
        GW::AgentLiving* player = GW::Agents::GetControlledCharacter();
        if (player) {
            ImGui::Text("Player Model ID: %lu", player->agent_id);
            
            if (ImGui::Button("Snapshot Active Rendered Models")) {
                obj_file.open("C:\\guildlite_snapshot.obj");
                if (obj_file.is_open()) {
                    obj_file << "# Guildlite Scene Snapshot\n";
                    vertex_offset_accumulator = 1;
                    do_snapshot = true; // Will remain true for exactly one full frame
                    GW::Chat::WriteChat(GW::Chat::CHANNEL_GWCA1, L"Guildlite: Capturing next frame...");
                } else {
                    GW::Chat::WriteChat(GW::Chat::CHANNEL_GWCA1, L"Guildlite: Failed to open file for writing!");
                }
            }
            ImGui::TextWrapped("Clicking this will hook the DirectX pipeline and dump the entire rendered scene for one frame into C:\\guildlite_snapshot.obj.");
        }
    }
    ImGui::End();
}
