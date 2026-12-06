#include "NexusCapture.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "LevelEditorViewport.h"
#include "SEditorViewport.h"
#include "UnrealClient.h"
#include "UnrealEngine.h"
#include "Widgets/SWindow.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"

namespace UeNodeNexusBridge::Capture
{
FViewport* ResolveViewport(const FString& Target, FString& Resolved, FLevelEditorViewportClient*& LevelClient)
{
    LevelClient = nullptr;
    if (GEditor == nullptr)
    {
        return nullptr;
    }
    if (Target == TEXT("active"))
    {
        Resolved = TEXT("active");
        FViewport* ActiveViewport = GEditor->GetActiveViewport();
        if (ActiveViewport)
        {
            const auto& Clients = GEditor->GetLevelViewportClients();
            if (const auto* Match = Clients.FindByPredicate([ActiveViewport](const FLevelEditorViewportClient* Client)
                { return Client && Client->Viewport == ActiveViewport; }))
            {
                LevelClient = *Match;
            }
        }
        return ActiveViewport;
    }
    if (Target == TEXT("pie") && GEditor->PlayWorld && GEngine && GEngine->GameViewport)
    {
        Resolved = TEXT("pie");
        return GEngine->GameViewport->Viewport;
    }
    if (Target != TEXT("level"))
    {
        return nullptr;
    }
    if (GCurrentLevelEditingViewportClient && GCurrentLevelEditingViewportClient->Viewport)
    {
        Resolved = TEXT("level_current");
        LevelClient = GCurrentLevelEditingViewportClient;
        return LevelClient->Viewport;
    }
    for (FLevelEditorViewportClient* Client : GEditor->GetLevelViewportClients())
    {
        if (Client && Client->Viewport && Client->IsPerspective())
        {
            Resolved = TEXT("level_perspective");
            LevelClient = Client;
            return Client->Viewport;
        }
    }
    return nullptr;
}

bool ReadViewportState(FViewport& Viewport, FLevelEditorViewportClient* LevelClient, FJsonObject& State)
{
    const FIntPoint Size = Viewport.GetSizeXY();
    const auto Widget = LevelClient ? LevelClient->GetEditorViewportWidget() : nullptr;
    const auto Window = Widget && FSlateApplication::IsInitialized()
        ? FSlateApplication::Get().FindWidgetWindow(Widget.ToSharedRef()) : nullptr;
    const bool bVisible = (!LevelClient || LevelClient->IsVisible())
        && (!Window || (Window->IsVisible() && !Window->IsWindowMinimized()));
    auto Dimensions = MakeShared<FJsonObject>();
    Dimensions->SetNumberField(TEXT("width"), Size.X);
    Dimensions->SetNumberField(TEXT("height"), Size.Y);
    State.SetObjectField(TEXT("viewport_size"), Dimensions);
    State.SetBoolField(TEXT("viewport_visible"), bVisible);
    State.SetBoolField(TEXT("has_focus"), Viewport.HasFocus());
    State.SetBoolField(TEXT("realtime"), !LevelClient || LevelClient->IsRealtime());
    return bVisible && Size.X > 0 && Size.Y > 0;
}

void InvalidateLevelViewport(FLevelEditorViewportClient* LevelClient)
{
    if (LevelClient && !LevelClient->IsRealtime())
    {
        LevelClient->Invalidate(false, false);
    }
}

void DrawLevelViewport(FLevelEditorViewportClient& LevelClient)
{
    FScopedConditionalWorldSwitcher WorldSwitcher(&LevelClient);
    LevelClient.Viewport->Draw(/*bShouldPresent=*/false);
}
}
