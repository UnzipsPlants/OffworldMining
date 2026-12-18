#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Input/Reply.h"
#include "Styling/SlateBrush.h"
#include "OSRMSVoxelWorld.h"
#include "OSRMSMapScreen.generated.h"

enum class EOSRMSMapView : uint8
{
	TopDown,
	Side
};

struct FOSRMSMapTileKey
{
	int32 Axis = 0;
	int32 Z = 0;
	int32 Level = 0;
	int32 Tx = 0;
	int32 Ty = 0;

	bool operator==(const FOSRMSMapTileKey& Other) const
	{
		return Axis == Other.Axis && Z == Other.Z && Level == Other.Level && Tx == Other.Tx && Ty == Other.Ty;
	}
};

FORCEINLINE uint32 GetTypeHash(const FOSRMSMapTileKey& Key)
{
	return HashCombine(HashCombine(HashCombine(HashCombine(::GetTypeHash(Key.Axis), ::GetTypeHash(Key.Z)), ::GetTypeHash(Key.Level)), ::GetTypeHash(Key.Tx)), ::GetTypeHash(Key.Ty));
}

// One tile of the map cache: 128 x 128 cells of one layer at one zoom level.
struct FOSRMSMapTile
{
	TArray<uint8> State;
	TArray<FColor> Colour;
	TArray<uint8> Resource;
	int32 ValidRows = 0;
	int32 RebuildRow = 0;
	int32 EditVersion = -1;
	uint64 LastUsedFrame = 0;
};

class AOSRMSScanOverview;
class APlayerController;
class SImage;
class STextBlock;
class SWidget;
class UTexture2D;

/**
 * Step 9b-1: the HIVE scan screen. A map of one layer at a chosen depth, a Scan button with a pulse,
 * an info panel and a legend. Opened from the overview camera (OSRMS.Scan.Start, then the HIVE-scan button).
 */
UCLASS(NotPlaceable)
class AOSRMSMapScreen : public AActor
{
	GENERATED_BODY()

public:
	AOSRMSMapScreen();

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	bool Open(AOSRMSScanOverview* InOverview);
	void Close();
	bool IsOpen() const { return bOpen; }

private:
	FReply OnScanClicked();
	FReply OnBackClicked();
	FReply OnResourceClicked(int32 ResourceIndex);
	FReply OnTopViewClicked();
	FReply OnSideViewClicked();
	void SetViewMode(EOSRMSMapView NewMode);
	void ToggleSideAxis();
	void RenderCells(int32 Axis, int32 Plane, double RowCentre, double ColCentre);
	void RenderSideView();
	void UploadMapPixels();
	void BuildWidgets();
	void StartPulse();
	void UpdatePulse(float DeltaSeconds);
	void UpdateInput(APlayerController& PlayerController, float DeltaSeconds);
	void UpdateCache(double BudgetSeconds);
	void RenderMap();
	bool ResizeMap(int32 NewWidth, int32 NewHeight);
	void UpdateMapSize();
	void BuildAsteroidBase();
	void RenderAsteroidMap();
	void UpdateInfoText();
	void LoadStarTexture();
	void UpdateStarRegion();

	bool bOpen = false;
	TWeakObjectPtr<AOSRMSScanOverview> Overview;

	FVector HiveMeters = FVector::ZeroVector;
	FOSRMSBlockCoord HiveBlock;
	int32 TopZ = 4999;
	int32 DepthBlocks = 0;
	int32 FilterResource = -1;
	EOSRMSMapView ViewMode = EOSRMSMapView::TopDown;
	int32 SideAxis = 1;
	int32 SidePlane = 0;
	double SideCenterH = 0.0;
	double SideCenterZ = 0.0;
	int32 MaxDepthBlocks = 250;
	double CenterX = 0.0;
	double CenterY = 0.0;
	double PixelsPerMeter = 2.0;

	TMap<FOSRMSMapTileKey, FOSRMSMapTile> Tiles;
	TArray<FOSRMSMapTileKey> PendingTiles;
	int32 CurrentLevel = 0;
	int32 CurrentZ = 0;
	int32 MapBoundBlocks = 5200;
	uint64 FrameCounter = 0;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> MapTexture;
	TArray<FColor> Pixels;
	FSlateBrush MapBrush;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> StarTexture;
	FSlateBrush StarBrush;
	bool bMapDirty = true;
	int32 LastKnownVersion = -1;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> AsteroidTexture;
	TArray<FColor> AsteroidPixels;
	TArray<FColor> AsteroidBase;
	TArray<double> AsteroidOutlineRadius;
	FSlateBrush AsteroidBrush;
	double AsteroidPixelsPerMeter = 0.0;

	bool bHover = false;
	FOSRMSBlockCoord HoverBlock;
	bool bPanning = false;
	double LastCursorPx = 0.0;
	double LastCursorPy = 0.0;

	double ScanRadiusMeters = 250.0;
	double PulseSeconds = 2.5;
	bool bPulsing = false;
	double PulseTime = 0.0;
	double PulsePrevRadius = -1.0;
	double PulseRadius = 0.0;
	int64 PulseNewTotal = 0;
	double PulseMsTotal = 0.0;
	double PulseMsWorst = 0.0;

	TSharedPtr<SWidget> Container;
	TSharedPtr<SImage> MapImage;
	TSharedPtr<STextBlock> InfoText;
	FString LastInfo;
};