#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Input/Reply.h"
#include "OSRMSScanOverview.generated.h"

class ACameraActor;
class APlayerController;
class SWidget;
class STextBlock;

/**
 * Step 9b: overview camera above the terrain with a HIVE-map button and a small info panel under the cursor.
 * The HIVE-map button opens the map screen (AOSRMSMapScreen). Only works while playing (PIE or Game).
 * Started with OSRMS.Scan.Start.
 */
UCLASS(NotPlaceable)
class AOSRMSScanOverview : public AActor
{
	GENERATED_BODY()

public:
	AOSRMSScanOverview();

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	bool Activate();
	void Deactivate();
	bool IsActive() const { return bActive; }

	// Hides the overview interface and stops its camera control while the map screen is open.
	void SetPaused(bool bInPaused);

private:
	FReply OnMapClicked();
	void ComputeFrame(const FVector& Up, FVector& OutForward, FVector& OutRight) const;
	void MoveCamera(APlayerController& PlayerController, float DeltaSeconds);
	void UpdateInfo(APlayerController& PlayerController);

	bool bActive = false;
	bool bPaused = false;
	bool bPreviousShowCursor = false;
	TWeakObjectPtr<ACameraActor> Camera;

	FVector HiveMeters = FVector::ZeroVector;
	FVector GroundDirection = FVector(0.0, 0.0, 1.0);
	double YawDegrees = 0.0;
	double PitchDownDegrees = 55.0;
	double HeightMeters = 60.0;

	int32 InspectDepth = 0;

	TSharedPtr<SWidget> Container;
	TSharedPtr<STextBlock> PanelText;
};