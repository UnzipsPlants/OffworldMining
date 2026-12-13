#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Input/Reply.h"
#include "Styling/SlateBrush.h"
#include "OSRMSVoxelWorld.h"
#include "OSRMSMapScreen.generated.h"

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
	void BuildWidgets();
	void StartPulse();
	void UpdatePulse(float DeltaSeconds);
	void UpdateInput(APlayerController& PlayerController);
	void UpdateCache(double BudgetSeconds);
	void RenderMap();
	void UpdateInfoText();

	bool bOpen = false;
	TWeakObjectPtr<AOSRMSScanOverview> Overview;

	FVector HiveMeters = FVector::ZeroVector;
	FOSRMSBlockCoord HiveBlock;
	int32 TopZ = 4999;
	int32 DepthBlocks = 0;
	double CenterX = 0.0;
	double CenterY = 0.0;
	double PixelsPerMeter = 2.0;

	TArray<FColor> CacheColour;
	TArray<uint8> CacheState;
	int32 CacheZ = MIN_int32;
	int32 CacheEditVersion = -1;
	int32 CacheBuiltRows = 0;
	int32 RebuildRow = 0;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> MapTexture;
	TArray<FColor> Pixels;
	FSlateBrush MapBrush;
	bool bMapDirty = true;
	int32 LastKnownVersion = -1;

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