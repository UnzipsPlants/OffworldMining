#include "OSRMSAreaSelector.h"

#include "OSRMSDigger.h"
#include "OSRMSDigManager.h"
#include "Camera/CameraActor.h"
#include "Components/SceneComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Math/RotationMatrix.h"

DEFINE_LOG_CATEGORY_STATIC(LogOSRMSSelect, Log, All);

namespace
{
	constexpr int32 MessageKeyHelp = 7201;
	constexpr int32 MessageKeyStatus = 7202;
	constexpr int32 MinDepth = 1;
	constexpr int32 MaxDepth = 20;

	AOSRMSDigManager* FindOrSpawnManager(UWorld* World)
	{
		for (TActorIterator<AOSRMSDigManager> It(World); It; ++It)
		{
			return *It;
		}
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		return World->SpawnActor<AOSRMSDigManager>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	}
}

AOSRMSAreaSelector::AOSRMSAreaSelector()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

	// Defaults; the ini file can override them.
	SelectKey = EKeys::LeftMouseButton;
	ConfirmKey = EKeys::Enter;
	CancelKey = EKeys::BackSpace;
}

bool AOSRMSAreaSelector::Activate(bool bUseTestCamera)
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return false;
	}
	APlayerController* PlayerController = World->GetFirstPlayerController();
	if (!PlayerController)
	{
		return false;
	}
	if (bActive)
	{
		Deactivate();
	}

	// Fall back to the defaults when a key from the ini file is invalid.
	if (!SelectKey.IsValid())
	{
		UE_LOG(LogOSRMSSelect, Warning, TEXT("SelectKey in the ini file is invalid; using the left mouse button."));
		SelectKey = EKeys::LeftMouseButton;
	}
	if (!ConfirmKey.IsValid())
	{
		ConfirmKey = EKeys::Enter;
	}
	if (!CancelKey.IsValid())
	{
		CancelKey = EKeys::BackSpace;
	}

	bPreviousShowCursor = PlayerController->bShowMouseCursor;
	PlayerController->bShowMouseCursor = true;
	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	PlayerController->SetInputMode(InputMode);

	if (bUseTestCamera)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		const FVector TopOfAsteroid = OSRMSBlockToWorldCm(FOSRMSBlockCoord(0, 0, 5000));
		TestCameraRotation = FRotator(-40.0, 0.0, 0.0);
		ACameraActor* Camera = World->SpawnActor<ACameraActor>(TopOfAsteroid + FVector(-3000.0, 0.0, 2500.0), TestCameraRotation, Params);
		if (Camera)
		{
			TestCamera = Camera;
			PlayerController->SetViewTarget(Camera);
			// The pawn must not move or turn while the test camera is used.
			PlayerController->SetIgnoreMoveInput(true);
			PlayerController->SetIgnoreLookInput(true);
		}
	}

	SelectionMode = ESelectionMode::Idle;
	LastEditVersion = -1;
	bActive = true;
	UE_LOG(LogOSRMSSelect, Log, TEXT("Area selection started. %s drag = select, %s = confirm, %s = cancel, scroll = depth."),
		*SelectKey.GetDisplayName().ToString(), *ConfirmKey.GetDisplayName().ToString(), *CancelKey.GetDisplayName().ToString());
	return true;
}
void AOSRMSAreaSelector::Deactivate()
{
	if (!bActive)
	{
		return;
	}
	bActive = false;
	SelectionMode = ESelectionMode::Idle;

	UWorld* World = GetWorld();
	APlayerController* PlayerController = World ? World->GetFirstPlayerController() : nullptr;
	if (PlayerController)
	{
		PlayerController->bShowMouseCursor = bPreviousShowCursor;
		if (bPreviousShowCursor)
		{
			PlayerController->SetInputMode(FInputModeGameAndUI());
		}
		else
		{
			PlayerController->SetInputMode(FInputModeGameOnly());
		}
		PlayerController->ResetIgnoreMoveInput();
		PlayerController->ResetIgnoreLookInput();
		if (TestCamera.IsValid() && PlayerController->GetPawn())
		{
			PlayerController->SetViewTarget(PlayerController->GetPawn());
		}
	}
	if (ACameraActor* Camera = TestCamera.Get())
	{
		Camera->Destroy();
	}
	TestCamera.Reset();
	UE_LOG(LogOSRMSSelect, Log, TEXT("Area selection stopped."));
}

void AOSRMSAreaSelector::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Deactivate();
	Super::EndPlay(EndPlayReason);
}

void AOSRMSAreaSelector::SetDepth(int32 InDepthBlocks)
{
	DepthBlocks = FMath::Clamp(InDepthBlocks, MinDepth, MaxDepth);
}

void AOSRMSAreaSelector::ComputeSelectionBox(const FOSRMSBlockCoord& CornerA, const FOSRMSBlockCoord& CornerB, int32 InDepthBlocks, FOSRMSBlockCoord& OutMin, FIntVector& OutSize)
{
	const int32 Depth = FMath::Max(1, InDepthBlocks);
	int32 Lo[3] = { FMath::Min(CornerA.X, CornerB.X), FMath::Min(CornerA.Y, CornerB.Y), FMath::Min(CornerA.Z, CornerB.Z) };
	int32 Hi[3] = { FMath::Max(CornerA.X, CornerB.X), FMath::Max(CornerA.Y, CornerB.Y), FMath::Max(CornerA.Z, CornerB.Z) };

	// The depth goes along the axis that points most directly away from the asteroid centre at the first corner.
	const double Centre[3] = { double(CornerA.X) + 0.5, double(CornerA.Y) + 0.5, double(CornerA.Z) + 0.5 };
	int32 Axis = 0;
	for (int32 i = 1; i < 3; ++i)
	{
		if (FMath::Abs(Centre[i]) > FMath::Abs(Centre[Axis]))
		{
			Axis = i;
		}
	}
	if (Centre[Axis] >= 0.0)
	{
		Lo[Axis] -= (Depth - 1);
	}
	else
	{
		Hi[Axis] += (Depth - 1);
	}

	OutMin = FOSRMSBlockCoord(Lo[0], Lo[1], Lo[2]);
	OutSize = FIntVector(Hi[0] - Lo[0] + 1, Hi[1] - Lo[1] + 1, Hi[2] - Lo[2] + 1);
}

bool AOSRMSAreaSelector::RayHitSolid(const FOSRMSVoxelWorld& Voxel, const FVector& OriginMeters, const FVector& DirectionNormalised, FOSRMSBlockCoord& OutBlock)
{
	// Only the part of the ray inside the bounding sphere of the asteroid matters.
	const double BoundRadius = Voxel.GetMaxSurfaceRadius() + 2.0;
	const double B = FVector::DotProduct(OriginMeters, DirectionNormalised);
	const double C = OriginMeters.SizeSquared() - BoundRadius * BoundRadius;
	const double Discriminant = B * B - C;
	if (Discriminant < 0.0)
	{
		return false;
	}
	const double Root = FMath::Sqrt(Discriminant);
	const double TEnd = -B + Root;
	if (TEnd < 0.0)
	{
		return false;
	}

	double T = FMath::Max(0.0, -B - Root);
	int32 Guard = 0;
	while (T <= TEnd && Guard++ < 200000)
	{
		const FVector P = OriginMeters + DirectionNormalised * T;
		const double Gap = P.Size() - Voxel.GetSurfaceRadius(P);
		if (Gap > 8.0)
		{
			// Far above the surface and the rocks: take a big safe step.
			T += (Gap - 7.0) * 0.5;
			continue;
		}

		const FOSRMSBlockCoord Coord = FOSRMSVoxelWorld::WorldMetersToBlock(P);
		if (Voxel.GetBlockState(Coord) == EOSRMSBlockState::Solid)
		{
			OutBlock = Coord;
			return true;
		}
		if (Gap > 8.0 && FVector::DotProduct(P, DirectionNormalised) > 0.0)
		{
			// Moving away from the asteroid.
			break;
		}
		T += 0.1;
	}
	return false;
}

bool AOSRMSAreaSelector::TraceCursor(APlayerController& PlayerController, FOSRMSBlockCoord& OutBlock) const
{
	FVector WorldLocation;
	FVector WorldDirection;
	if (!PlayerController.DeprojectMousePositionToWorld(WorldLocation, WorldDirection))
	{
		return false;
	}
	const FVector OriginMeters = (WorldLocation - OSRMSAsteroidCentreWorldCm()) / 100.0;
	return RayHitSolid(OSRMSGetDebugVoxelWorld(), OriginMeters, WorldDirection.GetSafeNormal(), OutBlock);
}

void AOSRMSAreaSelector::DrawBlock(const FOSRMSBlockCoord& Block, const FColor& Colour, float Thickness) const
{
	DrawDebugBox(GetWorld(), OSRMSBlockToWorldCm(Block) + FVector(50.0), FVector(50.0), Colour, false, 0.0f, 0, Thickness);
}

void AOSRMSAreaSelector::MoveTestCamera(APlayerController& PlayerController, float DeltaSeconds)
{
	ACameraActor* Camera = TestCamera.Get();
	if (!Camera)
	{
		return;
	}

	// Look around while the right mouse button is held.
	if (PlayerController.IsInputKeyDown(EKeys::RightMouseButton))
	{
		float DeltaX = 0.0f;
		float DeltaY = 0.0f;
		PlayerController.GetInputMouseDelta(DeltaX, DeltaY);
		TestCameraRotation.Yaw += double(DeltaX) * 0.15;
		TestCameraRotation.Pitch = FMath::Clamp(TestCameraRotation.Pitch + double(DeltaY) * 0.15, -89.0, 89.0);
	}
	TestCameraRotation.Roll = 0.0;

	const FRotationMatrix Frame(TestCameraRotation);
	const FVector Forward = Frame.GetUnitAxis(EAxis::X);
	const FVector Right = Frame.GetUnitAxis(EAxis::Y);

	FVector Location = Camera->GetActorLocation();
	double Speed = FMath::Max(800.0, FMath::Abs(Location.Z) * 0.8);
	if (PlayerController.IsInputKeyDown(EKeys::LeftShift))
	{
		Speed *= 3.0;
	}
	const double Step = Speed * double(DeltaSeconds);

	if (PlayerController.IsInputKeyDown(EKeys::W)) { Location += Forward * Step; }
	if (PlayerController.IsInputKeyDown(EKeys::S)) { Location -= Forward * Step; }
	if (PlayerController.IsInputKeyDown(EKeys::D)) { Location += Right * Step; }
	if (PlayerController.IsInputKeyDown(EKeys::A)) { Location -= Right * Step; }
	if (PlayerController.IsInputKeyDown(EKeys::E)) { Location.Z += Step; }
	if (PlayerController.IsInputKeyDown(EKeys::Q)) { Location.Z -= Step; }
	Location.Z = FMath::Clamp(Location.Z, 300.0, 300000.0);

	Camera->SetActorLocationAndRotation(Location, TestCameraRotation);

	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(MessageKeyHelp + 2, 0.0f, FColor::Cyan,
			FString::Printf(TEXT("Camera: W A S D = move, Q E = down / up, hold right mouse button = look around, Shift = faster | position (%.0f, %.0f, %.0f) cm"),
				Location.X, Location.Y, Location.Z));
	}
}

void AOSRMSAreaSelector::DrawSelection()
{
	FOSRMSBlockCoord Min;
	FIntVector Size;
	ComputeSelectionBox(CornerA, CornerB, DepthBlocks, Min, Size);
	const int64 Total = int64(Size.X) * int64(Size.Y) * int64(Size.Z);
	const bool bTooLarge = Total > MaxSelectionBlocks;

	// Count the blocks only when the selection or the terrain changed.
	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	if (!bTooLarge && (!(Min == LastMin) || Size != LastSize || Voxel.GetEditVersion() != LastEditVersion))
	{
		LastMin = Min;
		LastSize = Size;
		LastEditVersion = Voxel.GetEditVersion();
		SolidCount = 0;
		ProtectedCount = 0;
		for (int32 X = Min.X; X < Min.X + Size.X; ++X)
		{
			for (int32 Y = Min.Y; Y < Min.Y + Size.Y; ++Y)
			{
				for (int32 Z = Min.Z; Z < Min.Z + Size.Z; ++Z)
				{
					const FOSRMSBlockCoord Coord(X, Y, Z);
					if (Voxel.GetBlockState(Coord) == EOSRMSBlockState::Solid)
					{
						++SolidCount;
						if (Voxel.IsProtected(Coord))
						{
							++ProtectedCount;
						}
					}
				}
			}
		}
	}

	const int32 Diggable = SolidCount - ProtectedCount;
	FColor Colour = FColor::Green;
	if (bTooLarge || Diggable <= 0)
	{
		Colour = FColor::Red;
	}
	else if (ProtectedCount > 0)
	{
		Colour = FColor::Orange;
	}

	DrawDebugBox(GetWorld(), OSRMSBlockToWorldCm(Min) + FVector(Size) * 50.0, FVector(Size) * 50.0, Colour, false, 0.0f, 0, 6.0f);

	if (GEngine)
	{
		const FString Text = bTooLarge
			? FString::Printf(TEXT("Selection: %d x %d x %d = %lld blocks - too large (maximum %d)"), Size.X, Size.Y, Size.Z, Total, MaxSelectionBlocks)
			: FString::Printf(TEXT("Selection: %d x %d x %d = %lld blocks | solid %d | protected %d | to dig %d | depth %d"),
				Size.X, Size.Y, Size.Z, Total, SolidCount, ProtectedCount, Diggable, DepthBlocks);
		GEngine->AddOnScreenDebugMessage(MessageKeyStatus, 0.0f, Colour, Text);
	}
}

void AOSRMSAreaSelector::Confirm()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	FOSRMSBlockCoord Min;
	FIntVector Size;
	ComputeSelectionBox(CornerA, CornerB, DepthBlocks, Min, Size);
	if (int64(Size.X) * int64(Size.Y) * int64(Size.Z) > MaxSelectionBlocks)
	{
		UE_LOG(LogOSRMSSelect, Warning, TEXT("The selection is too large (maximum %d blocks)."), MaxSelectionBlocks);
		return;
	}

	AOSRMSDigManager* Manager = FindOrSpawnManager(World);
	if (!Manager)
	{
		return;
	}

	int32 Skipped = 0;
	const int32 Added = Manager->AddVolume(Min, Size, &Skipped);
	UE_LOG(LogOSRMSSelect, Log, TEXT("Dig order: %d blocks added, %d protected blocks skipped (box %d x %d x %d from block (%d,%d,%d))."),
		Added, Skipped, Size.X, Size.Y, Size.Z, Min.X, Min.Y, Min.Z);

	int32 DiggerCount = 0;
	for (TActorIterator<AOSRMSDigger> It(World); It; ++It)
	{
		++DiggerCount;
	}
	if (DiggerCount == 0)
	{
		UE_LOG(LogOSRMSSelect, Warning, TEXT("There is no Digger to carry out the order. Use OSRMS.Start.Place or OSRMS.Digger.Spawn."));
	}
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(MessageKeyStatus + 10, 4.0f, FColor::Cyan,
			FString::Printf(TEXT("Dig order confirmed: %d blocks (%d protected skipped)"), Added, Skipped));
	}

	SelectionMode = ESelectionMode::Idle;
}

void AOSRMSAreaSelector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	UWorld* World = GetWorld();
	APlayerController* PlayerController = World ? World->GetFirstPlayerController() : nullptr;
	if (!bActive || !PlayerController)
	{
		return;
	}

	MoveTestCamera(*PlayerController, DeltaSeconds);

	FOSRMSBlockCoord Hover;
	const bool bHover = TraceCursor(*PlayerController, Hover);
	if (bHover)
	{
		DrawBlock(Hover, FColor::Yellow, 2.0f);
	}

	if (PlayerController->WasInputKeyJustPressed(EKeys::MouseScrollUp) || PlayerController->WasInputKeyJustPressed(EKeys::PageUp))
	{
		SetDepth(DepthBlocks + 1);
	}
	if (PlayerController->WasInputKeyJustPressed(EKeys::MouseScrollDown) || PlayerController->WasInputKeyJustPressed(EKeys::PageDown))
	{
		SetDepth(DepthBlocks - 1);
	}

	if (PlayerController->WasInputKeyJustPressed(CancelKey))
	{
		SelectionMode = ESelectionMode::Idle;
	}

	switch (SelectionMode)
	{
	case ESelectionMode::Idle:
	case ESelectionMode::Selected:
		if (bHover && PlayerController->WasInputKeyJustPressed(SelectKey))
		{
			CornerA = Hover;
			CornerB = Hover;
			SelectionMode = ESelectionMode::Dragging;
		}
		else if (SelectionMode == ESelectionMode::Selected && PlayerController->WasInputKeyJustPressed(ConfirmKey))
		{
			Confirm();
		}
		break;
	case ESelectionMode::Dragging:
		if (bHover)
		{
			CornerB = Hover;
		}
		if (PlayerController->WasInputKeyJustReleased(SelectKey))
		{
			SelectionMode = ESelectionMode::Selected;
		}
		break;
	}

	if (SelectionMode != ESelectionMode::Idle)
	{
		DrawSelection();
	}

	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(MessageKeyHelp, 0.0f, FColor::White,
			FString::Printf(TEXT("Area selection: hold %s and drag over the terrain | scroll = depth | %s = confirm | %s = cancel"),
				*SelectKey.GetDisplayName().ToString(), *ConfirmKey.GetDisplayName().ToString(), *CancelKey.GetDisplayName().ToString()));
	}
}