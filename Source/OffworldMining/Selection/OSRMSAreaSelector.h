#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "OSRMSVoxelWorld.h"
#include "OSRMSAreaSelector.generated.h"

class ACameraActor;
class APlayerController;

/**
 * Cursor selection of a dig area (step 8b). Hold the select key and drag over the terrain to choose two corners;
 * the box is extended downwards by the selected depth. Enter confirms and sends the area to the dig manager.
 * Only works while playing (PIE or Game). Blocks in protected boxes (under the HIVE) are skipped.
 * Keys can be overridden in Config/DefaultGame.ini, section [/Script/OffworldMining.OSRMSAreaSelector].
 */
UCLASS(Config = Game, NotPlaceable)
class AOSRMSAreaSelector : public AActor
{
	GENERATED_BODY()

public:
	AOSRMSAreaSelector();

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// Starts the selection mode: shows the mouse cursor and reacts to the select key.
	// With bUseTestCamera a simple top-down camera above the top of the asteroid is used (W A S D pan, Q E height).
	bool Activate(bool bUseTestCamera);
	void Deactivate();
	bool IsActive() const { return bActive; }

	void SetDepth(int32 InDepthBlocks);
	int32 GetDepth() const { return DepthBlocks; }

	// Largest selection that can be confirmed (the same limit as OSRMS.Digger.Dig).
	static constexpr int32 MaxSelectionBlocks = 20000;

	// Builds the box from two corner blocks: it spans both corners and extends InDepthBlocks - 1 blocks
	// towards the asteroid centre along the axis that points most directly away from the centre.
	static void ComputeSelectionBox(const FOSRMSBlockCoord& CornerA, const FOSRMSBlockCoord& CornerB, int32 InDepthBlocks, FOSRMSBlockCoord& OutMin, FIntVector& OutSize);

	// Finds the first solid block along a ray (origin and direction in meters from the asteroid centre).
	static bool RayHitSolid(const FOSRMSVoxelWorld& Voxel, const FVector& OriginMeters, const FVector& DirectionNormalised, FOSRMSBlockCoord& OutBlock);

private:
	enum class ESelectionMode : uint8 { Idle, Dragging, Selected };

	bool TraceCursor(APlayerController& PlayerController, FOSRMSBlockCoord& OutBlock) const;
	void DrawBlock(const FOSRMSBlockCoord& Block, const FColor& Colour, float Thickness) const;
	void DrawSelection();
	void Confirm();
	void MoveTestCamera(APlayerController& PlayerController, float DeltaSeconds);

	// Key that starts and ends the drag. Change it when the camera uses the same key.
	UPROPERTY(Config)
	FKey SelectKey;

	UPROPERTY(Config)
	FKey ConfirmKey;

	// Not Escape: that ends a play-in-editor session.
	UPROPERTY(Config)
	FKey CancelKey;

	bool bActive = false;
	bool bPreviousShowCursor = false;
	ESelectionMode SelectionMode = ESelectionMode::Idle;
	FOSRMSBlockCoord CornerA;
	FOSRMSBlockCoord CornerB;
	int32 DepthBlocks = 4;

	// Cached counts of the current selection.
	FOSRMSBlockCoord LastMin;
	FIntVector LastSize = FIntVector(0, 0, 0);
	int32 LastEditVersion = -1;
	int32 SolidCount = 0;
	int32 ProtectedCount = 0;

	TWeakObjectPtr<ACameraActor> TestCamera;
	FRotator TestCameraRotation = FRotator(-40.0, 0.0, 0.0);
};