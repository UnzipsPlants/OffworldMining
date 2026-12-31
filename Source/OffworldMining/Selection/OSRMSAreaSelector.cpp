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
#include "Materials/MaterialInterface.h"
#include "Math/RotationMatrix.h"
#include "ProceduralMeshComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogOSRMSSelect, Log, All);

namespace
{
	constexpr int32 MessageKeyHelp = 7201;
	constexpr int32 MessageKeyStatus = 7202;
	constexpr int32 MinDepth = 1;
	constexpr int32 MaxDepth = 20;
	constexpr int32 MaxDragBlocks = 200;  // largest width or height on a wall or ceiling
	constexpr int32 PreviewRadius = 3;    // 3 = a grid of 7 x 7 blocks around the cursor
	const TCHAR* const GridMaterialPath = TEXT("/Game/Selection/Materials/M_SelectionGrid.M_SelectionGrid");

	int32 AxisOf(const FIntVector& Direction)
	{
		return Direction.X != 0 ? 0 : (Direction.Y != 0 ? 1 : 2);
	}

	FIntVector AxisVector(int32 Axis, int32 Sign)
	{
		FIntVector Result(0, 0, 0);
		Result[Axis] = Sign;
		return Result;
	}

	FOSRMSBlockCoord Offset(const FOSRMSBlockCoord& Block, const FIntVector& Step)
	{
		return FOSRMSBlockCoord(Block.X + Step.X, Block.Y + Step.Y, Block.Z + Step.Z);
	}

	// "Up" is the axis that points most directly away from the centre of the asteroid.
	FIntVector UpAxisAt(const FOSRMSBlockCoord& Block)
	{
		const double Centre[3] = { double(Block.X) + 0.5, double(Block.Y) + 0.5, double(Block.Z) + 0.5 };
		int32 Axis = 0;
		for (int32 i = 1; i < 3; ++i)
		{
			if (FMath::Abs(Centre[i]) > FMath::Abs(Centre[Axis]))
			{
				Axis = i;
			}
		}
		return AxisVector(Axis, Centre[Axis] >= 0.0 ? 1 : -1);
	}

	// The horizontal block direction that points most away from the camera.
	FIntVector HorizontalViewAxis(const FVector& View, const FIntVector& Up)
	{
		const int32 UpAxis = AxisOf(Up);
		int32 Axis = (UpAxis == 0) ? 1 : 0;
		for (int32 i = 0; i < 3; ++i)
		{
			if (i != UpAxis && FMath::Abs(View[i]) > FMath::Abs(View[Axis]))
			{
				Axis = i;
			}
		}
		return AxisVector(Axis, View[Axis] >= 0.0 ? 1 : -1);
	}

	const TCHAR* DirectionName(const FIntVector& Direction, const FIntVector& Up)
	{
		if (Direction == Up)
		{
			return TEXT("up");
		}
		return AxisOf(Direction) == AxisOf(Up) ? TEXT("down") : TEXT("into the wall");
	}

	// Triangles of the grid mesh, in cm relative to the component.
	struct FGridMesh
	{
		TArray<FVector> Vertices;
		TArray<int32> Triangles;
		TArray<FLinearColor> Colours;

		void Quad(const FVector& A, const FVector& B, const FVector& C, const FVector& D, const FLinearColor& Colour)
		{
			const int32 First = Vertices.Num();
			Vertices.Append({ A, B, C, D });
			Colours.Append({ Colour, Colour, Colour, Colour });
			Triangles.Append({ First, First + 1, First + 2, First, First + 2, First + 3 });
		}

		// Two crossed ribbons, so a line is visible from every side.
		void Line(const FVector& From, const FVector& To, const FLinearColor& Colour, double Width)
		{
			FVector SideA;
			FVector SideB;
			(To - From).GetSafeNormal().FindBestAxisVectors(SideA, SideB);
			SideA *= Width * 0.5;
			SideB *= Width * 0.5;
			Quad(From - SideA, To - SideA, To + SideA, From + SideA, Colour);
			Quad(From - SideB, To - SideB, To + SideB, From + SideB, Colour);
		}

		// The face of a block that looks against Inward, drawn slightly in front of the block.
		void BlockFace(const FVector& BlockMin, const FIntVector& Inward, const FLinearColor& Colour, double Width)
		{
			const int32 Axis = AxisOf(Inward);
			const int32 U = (Axis + 1) % 3;
			const int32 V = (Axis + 2) % 3;
			FVector Corner = BlockMin;
			Corner[Axis] += (Inward[Axis] > 0) ? -4.0 : 104.0;
			FVector StepU = FVector::ZeroVector;
			FVector StepV = FVector::ZeroVector;
			StepU[U] = 100.0;
			StepV[V] = 100.0;
			Line(Corner, Corner + StepU, Colour, Width);
			Line(Corner + StepU, Corner + StepU + StepV, Colour, Width);
			Line(Corner + StepU + StepV, Corner + StepV, Colour, Width);
			Line(Corner + StepV, Corner, Colour, Width);
		}

		// Faint faces with one grid line per block on all six sides of the box.
		void Volume(const FVector& Min, const FIntVector& Size, const FLinearColor& Colour)
		{
			FLinearColor Fill = Colour;
			Fill.A = 0.07f;
			FLinearColor Inner = Colour;
			Inner.A = 0.45f;
			FLinearColor Edge = Colour;
			Edge.A = 0.95f;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const int32 U = (Axis + 1) % 3;
				const int32 V = (Axis + 2) % 3;
				FVector FullU = FVector::ZeroVector;
				FVector FullV = FVector::ZeroVector;
				FullU[U] = Size[U] * 100.0;
				FullV[V] = Size[V] * 100.0;
				for (int32 Side = 0; Side < 2; ++Side)
				{
					FVector Corner = Min;
					Corner[Axis] += Side * Size[Axis] * 100.0;
					Quad(Corner, Corner + FullU, Corner + FullU + FullV, Corner + FullV, Fill);
					for (int32 i = 0; i <= Size[U]; ++i)
					{
						FVector Start = Corner;
						Start[U] += i * 100.0;
						const bool bEdge = (i == 0 || i == Size[U]);
						Line(Start, Start + FullV, bEdge ? Edge : Inner, bEdge ? 7.0 : 3.0);
					}
					for (int32 i = 0; i <= Size[V]; ++i)
					{
						FVector Start = Corner;
						Start[V] += i * 100.0;
						const bool bEdge = (i == 0 || i == Size[V]);
						Line(Start, Start + FullU, bEdge ? Edge : Inner, bEdge ? 7.0 : 3.0);
					}
				}
			}
		}

		// Arrow that ends on Tip and points along Inward.
		void Arrow(const FVector& Tip, const FIntVector& Inward, const FLinearColor& Colour)
		{
			const FVector Forward(Inward);
			const FVector Start = Tip - Forward * 180.0;
			FVector SideA;
			FVector SideB;
			Forward.FindBestAxisVectors(SideA, SideB);
			Line(Start, Tip, Colour, 10.0);
			for (const FVector& Side : { SideA, -SideA, SideB, -SideB })
			{
				Line(Tip, Tip - Forward * 50.0 + Side * 30.0, Colour, 8.0);
			}
		}
	};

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

	Grid = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Grid"));
	Grid->SetupAttachment(RootComponent);
	Grid->SetUsingAbsoluteLocation(true);
	Grid->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Grid->SetCastShadow(false);

	// Defaults; the ini file can override them.
	SelectKey = EKeys::LeftMouseButton;
	ConfirmKey = EKeys::Enter;
	CancelKey = EKeys::BackSpace;
	DirectionKey = EKeys::R;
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
	if (!DirectionKey.IsValid())
	{
		DirectionKey = EKeys::R;
	}

	if (!GridMaterial)
	{
		GridMaterial = LoadObject<UMaterialInterface>(nullptr, GridMaterialPath, nullptr, LOAD_NoWarn);
	}
	if (!GridMaterial)
	{
		UE_LOG(LogOSRMSSelect, Warning, TEXT("M_SelectionGrid not found in /Game/Selection/Materials; debug lines are used instead."));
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
	DirectionStep = 0;
	GridSignature.Reset();
	LastEditVersion = -1;
	bActive = true;
	UE_LOG(LogOSRMSSelect, Log, TEXT("Area selection started. %s drag = select, %s = confirm, %s = cancel, scroll = depth, %s = depth direction."),
		*SelectKey.GetDisplayName().ToString(), *ConfirmKey.GetDisplayName().ToString(), *CancelKey.GetDisplayName().ToString(), *DirectionKey.GetDisplayName().ToString());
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
	Grid->ClearAllMeshSections();
	GridSignature.Reset();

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
	// Without a chosen face the depth goes downwards.
	const FIntVector Up = UpAxisAt(CornerA);
	ComputeSelectionBox(CornerA, CornerB, InDepthBlocks, FIntVector(-Up.X, -Up.Y, -Up.Z), OutMin, OutSize);
}

void AOSRMSAreaSelector::ComputeSelectionBox(const FOSRMSBlockCoord& CornerA, const FOSRMSBlockCoord& CornerB, int32 InDepthBlocks, const FIntVector& InInward, FOSRMSBlockCoord& OutMin, FIntVector& OutSize)
{
	const int32 Depth = FMath::Max(1, InDepthBlocks);
	int32 Lo[3] = { FMath::Min(CornerA.X, CornerB.X), FMath::Min(CornerA.Y, CornerB.Y), FMath::Min(CornerA.Z, CornerB.Z) };
	int32 Hi[3] = { FMath::Max(CornerA.X, CornerB.X), FMath::Max(CornerA.Y, CornerB.Y), FMath::Max(CornerA.Z, CornerB.Z) };

	const int32 Axis = AxisOf(InInward);
	if (InInward[Axis] < 0)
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

FIntVector AOSRMSAreaSelector::FindDigDirection(const FOSRMSVoxelWorld& Voxel, const FOSRMSBlockCoord& Hit, const FVector& OriginMeters, const FVector& DirectionNormalised)
{
	// The face through which the cursor ray enters the block.
	const double Low[3] = { double(Hit.X), double(Hit.Y), double(Hit.Z) };
	double BestEnter = -1.0e30;
	FIntVector ClickedFace(0, 0, 0);
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const double D = DirectionNormalised[Axis];
		if (FMath::Abs(D) < 1.0e-9)
		{
			continue;
		}
		const double Enter = (Low[Axis] + (D > 0.0 ? 0.0 : 1.0) - OriginMeters[Axis]) / D;
		if (Enter > BestEnter)
		{
			BestEnter = Enter;
			ClickedFace = AxisVector(Axis, D > 0.0 ? -1 : 1);
		}
	}

	// The open space around the block shows which way the surface faces. This keeps a rough floor a floor.
	FVector Open = FVector::ZeroVector;
	for (int32 X = -2; X <= 2; ++X)
	{
		for (int32 Y = -2; Y <= 2; ++Y)
		{
			for (int32 Z = -2; Z <= 2; ++Z)
			{
				if ((X != 0 || Y != 0 || Z != 0) && Voxel.GetBlockState(Offset(Hit, FIntVector(X, Y, Z))) != EOSRMSBlockState::Solid)
				{
					Open += FVector(X, Y, Z).GetSafeNormal();
				}
			}
		}
	}
	Open = Open.GetSafeNormal();

	const FIntVector Up = UpAxisAt(Hit);
	FIntVector Face = Up;
	double BestScore = -1.0e30;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		for (int32 Sign = -1; Sign <= 1; Sign += 2)
		{
			const FIntVector Normal = AxisVector(Axis, Sign);
			if (Voxel.GetBlockState(Offset(Hit, Normal)) == EOSRMSBlockState::Solid)
			{
				continue;
			}
			const double Score = FVector::DotProduct(Open, FVector(Normal))
				+ (Normal == ClickedFace ? 0.4 : 0.0) + (Normal == Up ? 0.1 : 0.0);
			if (Score > BestScore)
			{
				BestScore = Score;
				Face = Normal;
			}
		}
	}
	return FIntVector(-Face.X, -Face.Y, -Face.Z);
}

FIntVector AOSRMSAreaSelector::ChooseDirection(const FIntVector& Automatic, const FIntVector& Up, const FIntVector& ViewAxis) const
{
	const FIntVector Down(-Up.X, -Up.Y, -Up.Z);
	const int32 UpAxis = AxisOf(Up);
	// Right of the view direction on the horizontal plane.
	const FVector Side = FVector::CrossProduct(FVector(Up), FVector(ViewAxis));
	const FIntVector Right(FMath::RoundToInt32(Side.X), FMath::RoundToInt32(Side.Y), FMath::RoundToInt32(Side.Z));

	TArray<FIntVector, TInlineAllocator<8>> Options;
	Options.Add(Automatic);
	Options.AddUnique(Down);
	Options.AddUnique(ViewAxis);
	if (AxisOf(Right) != UpAxis)
	{
		Options.AddUnique(Right);
		Options.AddUnique(FIntVector(-Right.X, -Right.Y, -Right.Z));
	}
	Options.AddUnique(Up);
	return Options[DirectionStep % Options.Num()];
}

bool AOSRMSAreaSelector::CornerOnPlane(const FVector& OriginMeters, const FVector& Direction, FOSRMSBlockCoord& OutBlock) const
{
	const int32 Axis = AxisOf(Inward);
	const int32 Anchor[3] = { CornerA.X, CornerA.Y, CornerA.Z };
	if (FMath::Abs(Direction[Axis]) < 1.0e-4)
	{
		return false;
	}
	const double Plane = double(Anchor[Axis]) + (Inward[Axis] > 0 ? 0.0 : 1.0);
	const double T = (Plane - OriginMeters[Axis]) / Direction[Axis];
	if (T <= 0.0 || T > 2000.0)
	{
		return false;
	}
	const FVector Point = OriginMeters + Direction * T;
	int32 Corner[3];
	for (int32 i = 0; i < 3; ++i)
	{
		Corner[i] = (i == Axis) ? Anchor[i]
			: FMath::Clamp(FMath::FloorToInt32(Point[i]), Anchor[i] - (MaxDragBlocks - 1), Anchor[i] + (MaxDragBlocks - 1));
	}
	OutBlock = FOSRMSBlockCoord(Corner[0], Corner[1], Corner[2]);
	return true;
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

bool AOSRMSAreaSelector::GetCursorRay(APlayerController& PlayerController, FVector& OutOriginMeters, FVector& OutDirection) const
{
	FVector WorldLocation;
	FVector WorldDirection;
	if (!PlayerController.DeprojectMousePositionToWorld(WorldLocation, WorldDirection))
	{
		return false;
	}
	OutOriginMeters = (WorldLocation - OSRMSAsteroidCentreWorldCm()) / 100.0;
	OutDirection = WorldDirection.GetSafeNormal();
	return true;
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
	ComputeSelectionBox(CornerA, CornerB, DepthBlocks, Inward, Min, Size);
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
	SelectionStatus = 0;
	if (bTooLarge || Diggable <= 0)
	{
		Colour = FColor::Red;
		SelectionStatus = 2;
	}
	else if (ProtectedCount > 0)
	{
		Colour = FColor::Orange;
		SelectionStatus = 1;
	}

	if (!GridMaterial)
	{
		DrawDebugBox(GetWorld(), OSRMSBlockToWorldCm(Min) + FVector(Size) * 50.0, FVector(Size) * 50.0, Colour, false, 0.0f, 0, 6.0f);
	}

	if (GEngine)
	{
		const FIntVector Up = UpAxisAt(CornerA);
		const int32 DepthAxis = AxisOf(Inward);
		const int32 UpAxis = AxisOf(Up);
		int32 First = (DepthAxis + 1) % 3;
		int32 Second = (DepthAxis + 2) % 3;
		// On a wall the second number is the height.
		if (First == UpAxis)
		{
			Swap(First, Second);
		}
		const FString Text = bTooLarge
			? FString::Printf(TEXT("Selection: %d x %d x %d = %lld blocks - too large (maximum %d)"), Size.X, Size.Y, Size.Z, Total, MaxSelectionBlocks)
			: FString::Printf(TEXT("Selection: width %d x %s %d x depth %d (%s) | solid %d | protected %d | to dig %d"),
				Size[First], DepthAxis == UpAxis ? TEXT("length") : TEXT("height"), Size[Second], Size[DepthAxis],
				DirectionName(Inward, Up), SolidCount, ProtectedCount, Diggable);
		GEngine->AddOnScreenDebugMessage(MessageKeyStatus, 0.0f, Colour, Text);
	}
}

void AOSRMSAreaSelector::UpdateGrid(bool bHover, const FOSRMSBlockCoord& Hover, const FIntVector& HoverInward)
{
	if (!GridMaterial)
	{
		return;
	}
	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	const bool bSelection = SelectionMode != ESelectionMode::Idle;

	// Rebuild the mesh only when something visible changed.
	const FString Signature = FString::Printf(TEXT("%d %d,%d,%d %d,%d,%d %d,%d,%d %d,%d,%d %d %d,%d,%d %d %d"),
		bHover ? 1 : 0, Hover.X, Hover.Y, Hover.Z, HoverInward.X, HoverInward.Y, HoverInward.Z,
		CornerA.X, CornerA.Y, CornerA.Z, CornerB.X, CornerB.Y, CornerB.Z, DepthBlocks,
		Inward.X, Inward.Y, Inward.Z, bSelection ? SelectionStatus + 1 : 0, Voxel.GetEditVersion());
	if (Signature == GridSignature)
	{
		return;
	}
	GridSignature = Signature;
	Grid->ClearAllMeshSections();
	if (!bHover && !bSelection)
	{
		return;
	}

	const FOSRMSBlockCoord Origin = bSelection ? CornerA : Hover;
	const FVector OriginCm = OSRMSBlockToWorldCm(Origin);
	Grid->SetWorldLocation(OriginCm);
	const auto Local = [&OriginCm](const FOSRMSBlockCoord& Block) { return OSRMSBlockToWorldCm(Block) - OriginCm; };

	const FLinearColor Blue(0.05f, 0.45f, 1.0f, 1.0f);
	const FLinearColor Orange(1.0f, 0.35f, 0.02f, 1.0f);
	const FLinearColor Red(1.0f, 0.03f, 0.02f, 1.0f);
	const FLinearColor Yellow(1.0f, 0.8f, 0.05f, 1.0f);
	FGridMesh Mesh;

	if (SelectionMode == ESelectionMode::Idle)
	{
		// Grid on the surface around the cursor, following bumps of at most 3 blocks.
		const int32 Axis = AxisOf(HoverInward);
		for (int32 i = -PreviewRadius; i <= PreviewRadius; ++i)
		{
			for (int32 j = -PreviewRadius; j <= PreviewRadius; ++j)
			{
				FIntVector Step(0, 0, 0);
				Step[(Axis + 1) % 3] = i;
				Step[(Axis + 2) % 3] = j;
				for (int32 k = -3; k <= 3; ++k)
				{
					const FOSRMSBlockCoord Block = Offset(Offset(Hover, Step), HoverInward * k);
					if (Voxel.GetBlockState(Block) == EOSRMSBlockState::Solid
						&& Voxel.GetBlockState(Offset(Block, HoverInward * -1)) != EOSRMSBlockState::Solid)
					{
						FLinearColor Colour = Blue;
						Colour.A = 0.8f - 0.18f * FMath::Max(FMath::Abs(i), FMath::Abs(j));
						Mesh.BlockFace(Local(Block), HoverInward, Colour, 3.0);
						break;
					}
				}
			}
		}
	}
	else
	{
		FOSRMSBlockCoord Min;
		FIntVector Size;
		ComputeSelectionBox(CornerA, CornerB, DepthBlocks, Inward, Min, Size);
		const FLinearColor Colour = SelectionStatus == 2 ? Red : (SelectionStatus == 1 ? Orange : Blue);
		Mesh.Volume(Local(Min), Size, Colour);
		// Arrow on the middle of the front side.
		const int32 Axis = AxisOf(Inward);
		FVector Tip = Local(Min) + FVector(Size) * 50.0;
		Tip[Axis] -= Inward[Axis] * Size[Axis] * 50.0;
		Mesh.Arrow(Tip, Inward, Yellow);
	}

	if (bHover)
	{
		Mesh.BlockFace(Local(Hover), bSelection ? Inward : HoverInward, Yellow, 7.0);
		if (!bSelection)
		{
			const int32 Axis = AxisOf(HoverInward);
			FVector Tip = Local(Hover) + FVector(50.0);
			Tip[Axis] -= HoverInward[Axis] * 50.0;
			Mesh.Arrow(Tip, HoverInward, Yellow);
		}
	}

	if (Mesh.Vertices.Num() > 0)
	{
		Grid->CreateMeshSection_LinearColor(0, Mesh.Vertices, Mesh.Triangles, TArray<FVector>(), TArray<FVector2D>(), Mesh.Colours, TArray<FProcMeshTangent>(), false, false);
		Grid->SetMaterial(0, GridMaterial);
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
	ComputeSelectionBox(CornerA, CornerB, DepthBlocks, Inward, Min, Size);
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
	// Sideways orders are dug slice by slice from the front; other orders keep the highest layer first.
	const bool bSideways = AxisOf(Inward) != AxisOf(UpAxisAt(CornerA));
	const int32 Added = Manager->AddVolume(Min, Size, &Skipped, bSideways ? Inward : FIntVector(0, 0, 0));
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
	DirectionStep = 0;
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

	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	FVector RayOrigin = FVector::ZeroVector;
	FVector RayDirection = FVector::ForwardVector;
	const bool bRay = GetCursorRay(*PlayerController, RayOrigin, RayDirection);
	FOSRMSBlockCoord Hover;
	const bool bHover = bRay && RayHitSolid(Voxel, RayOrigin, RayDirection, Hover);

	FVector ViewLocation;
	FRotator ViewRotation;
	PlayerController->GetPlayerViewPoint(ViewLocation, ViewRotation);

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
		DirectionStep = 0;
	}
	if (PlayerController->WasInputKeyJustPressed(DirectionKey))
	{
		++DirectionStep;
		if (SelectionMode != ESelectionMode::Idle)
		{
			Inward = ChooseDirection(AutomaticInward, UpAxisAt(CornerA), AnchorViewAxis);
		}
	}

	// Direction that a click on the hovered block would use.
	FIntVector HoverAutomatic(0, 0, -1);
	FIntVector HoverInward(0, 0, -1);
	FIntVector HoverViewAxis(1, 0, 0);
	if (bHover)
	{
		const FIntVector Up = UpAxisAt(Hover);
		HoverAutomatic = FindDigDirection(Voxel, Hover, RayOrigin, RayDirection);
		HoverViewAxis = HorizontalViewAxis(ViewRotation.Vector(), Up);
		HoverInward = ChooseDirection(HoverAutomatic, Up, HoverViewAxis);
	}

	switch (SelectionMode)
	{
	case ESelectionMode::Idle:
	case ESelectionMode::Selected:
		if (bHover && PlayerController->WasInputKeyJustPressed(SelectKey))
		{
			// A new selection starts with the automatic direction again.
			if (SelectionMode == ESelectionMode::Selected)
			{
				DirectionStep = 0;
				HoverInward = ChooseDirection(HoverAutomatic, UpAxisAt(Hover), HoverViewAxis);
			}
			CornerA = Hover;
			CornerB = Hover;
			AutomaticInward = HoverAutomatic;
			AnchorViewAxis = HoverViewAxis;
			Inward = HoverInward;
			SelectionMode = ESelectionMode::Dragging;
		}
		else if (SelectionMode == ESelectionMode::Selected && PlayerController->WasInputKeyJustPressed(ConfirmKey))
		{
			Confirm();
		}
		break;
	case ESelectionMode::Dragging:
	{
		// Downwards the selection follows the terrain; otherwise it stays in the plane of the clicked face.
		const FIntVector Up = UpAxisAt(CornerA);
		if (Inward == FIntVector(-Up.X, -Up.Y, -Up.Z))
		{
			if (bHover)
			{
				CornerB = Hover;
			}
		}
		else if (bRay)
		{
			FOSRMSBlockCoord OnPlane;
			if (CornerOnPlane(RayOrigin, RayDirection, OnPlane))
			{
				CornerB = OnPlane;
			}
		}
		if (PlayerController->WasInputKeyJustReleased(SelectKey))
		{
			SelectionMode = ESelectionMode::Selected;
		}
		break;
	}
	}

	if (SelectionMode != ESelectionMode::Idle)
	{
		DrawSelection();
	}
	UpdateGrid(bHover, Hover, HoverInward);
	if (!GridMaterial && bHover)
	{
		DrawBlock(Hover, FColor::Yellow, 2.0f);
	}

	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(MessageKeyHelp, 0.0f, FColor::White,
			FString::Printf(TEXT("Area selection: hold %s and drag | scroll = depth | %s = depth direction | %s = confirm | %s = cancel"),
				*SelectKey.GetDisplayName().ToString(), *DirectionKey.GetDisplayName().ToString(),
				*ConfirmKey.GetDisplayName().ToString(), *CancelKey.GetDisplayName().ToString()));
	}
}
