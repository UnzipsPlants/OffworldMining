#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "OSRMSVoxelWorld.h"
#include "OSRMSAreaSelector.generated.h"

class ACameraActor;
class APlayerController;
class UMaterialInterface;
class UProceduralMeshComponent;

/**
 * Cursor selection of a dig area (step 8b). Hold the select key and drag over the terrain to choose two corners;
 * the box is extended by the selected depth away from the face that was clicked (floor = down, wall = into the wall).
 * The direction key changes the depth direction. Enter confirms and sends the area to the dig manager.
 * A transparent block grid is drawn with /Game/Selection/Materials/M_SelectionGrid (debug lines when it is missing).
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

	// Same, but extends InDepthBlocks - 1 blocks along Inward (one of the six block directions).
	static void ComputeSelectionBox(const FOSRMSBlockCoord& CornerA, const FOSRMSBlockCoord& CornerB, int32 InDepthBlocks, const FIntVector& InInward, FOSRMSBlockCoord& OutMin, FIntVector& OutSize);

	// Direction into the rock for a clicked block: based on the clicked face and the shape of the terrain around it.
	static FIntVector FindDigDirection(const FOSRMSVoxelWorld& Voxel, const FOSRMSBlockCoord& Hit, const FVector& OriginMeters, const FVector& DirectionNormalised);

	// Finds the first solid block along a ray (origin and direction in meters from the asteroid centre).
	static bool RayHitSolid(const FOSRMSVoxelWorld& Voxel, const FVector& OriginMeters, const FVector& DirectionNormalised, FOSRMSBlockCoord& OutBlock);

private:
	enum class ESelectionMode : uint8 { Idle, Dragging, Selected };

	bool GetCursorRay(APlayerController& PlayerController, FVector& OutOriginMeters, FVector& OutDirection) const;
	void DrawBlock(const FOSRMSBlockCoord& Block, const FColor& Colour, float Thickness) const;
	void DrawSelection();
	// Applies the direction key: the automatic direction or one of the other block directions.
	FIntVector ChooseDirection(const FIntVector& Automatic, const FIntVector& Up, const FIntVector& ViewAxis) const;
	// Corner under the cursor on the flat plane of the clicked face (walls and ceilings).
	bool CornerOnPlane(const FVector& OriginMeters, const FVector& Direction, FOSRMSBlockCoord& OutBlock) const;
	void UpdateGrid(bool bHover, const FOSRMSBlockCoord& Hover, const FIntVector& HoverInward);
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

	// Changes the depth direction.
	UPROPERTY(Config)
	FKey DirectionKey;

	// Transparent grid and selection volume.
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UProceduralMeshComponent> Grid;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> GridMaterial;

	// Depth direction of the current selection (into the rock).
	FIntVector Inward = FIntVector(0, 0, -1);
	FIntVector AutomaticInward = FIntVector(0, 0, -1);
	FIntVector AnchorViewAxis = FIntVector(1, 0, 0);
	int32 DirectionStep = 0;
	// Status of the current selection: 0 = valid, 1 = contains protected blocks, 2 = cannot be confirmed.
	int32 SelectionStatus = 0;
	FString GridSignature;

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