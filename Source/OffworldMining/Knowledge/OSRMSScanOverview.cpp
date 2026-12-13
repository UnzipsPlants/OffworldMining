#include "OSRMSScanOverview.h"

#include "OSRMSAreaSelector.h"
#include "OSRMSKnowledge.h"
#include "OSRMSMapScreen.h"
#include "OSRMSStartZone.h"
#include "OSRMSVoxelWorld.h"
#include "Camera/CameraActor.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Math/RotationMatrix.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWeakWidget.h"
#include "Widgets/Text/STextBlock.h"

DEFINE_LOG_CATEGORY_STATIC(LogOSRMSScan, Log, All);

namespace
{
	constexpr double ScanViewMinHeight = 30.0;
	constexpr double ScanViewMaxHeight = 100.0;

	FVector ScanViewMetersToWorldCm(const FVector& Meters)
	{
		return OSRMSAsteroidCentreWorldCm() + Meters * 100.0;
	}

	void ScanViewTangent(const FVector& Up, FVector& OutForward, FVector& OutRight)
	{
		const FVector Helper = (FMath::Abs(Up.X) < 0.9) ? FVector(1.0, 0.0, 0.0) : FVector(0.0, 1.0, 0.0);
		OutForward = (Helper - Up * FVector::DotProduct(Helper, Up)).GetSafeNormal();
		OutRight = FVector::CrossProduct(Up, OutForward);
	}
}

AOSRMSScanOverview::AOSRMSScanOverview()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void AOSRMSScanOverview::ComputeFrame(const FVector& Up, FVector& OutForward, FVector& OutRight) const
{
	FVector Forward0;
	FVector Right0;
	ScanViewTangent(Up, Forward0, Right0);
	const double Yaw = FMath::DegreesToRadians(YawDegrees);
	OutForward = Forward0 * FMath::Cos(Yaw) + Right0 * FMath::Sin(Yaw);
	OutRight = FVector::CrossProduct(Up, OutForward);
}

bool AOSRMSScanOverview::Activate()
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld() || !GEngine || !GEngine->GameViewport)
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

	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	const FVector Top = FVector(0.0, 0.0, 1.0);
	HiveMeters = Top * Voxel.GetSurfaceRadius(Top);
	for (TActorIterator<AOSRMSStartZone> It(World); It; ++It)
	{
		if (It->IsPlaced())
		{
			HiveMeters = It->GetHiveCentreMeters();
			break;
		}
	}

	// Start 40 m behind the HIVE so the HIVE is in view.
	const FVector HiveUp = HiveMeters.GetSafeNormal();
	YawDegrees = 0.0;
	FVector Forward;
	FVector Right;
	ComputeFrame(HiveUp, Forward, Right);
	GroundDirection = (HiveUp * Voxel.GetSurfaceRadius(HiveUp) - Forward * 40.0).GetSafeNormal();
	PitchDownDegrees = 55.0;
	HeightMeters = 60.0;
	InspectDepth = 0;
	bPaused = false;

	bPreviousShowCursor = PlayerController->bShowMouseCursor;
	PlayerController->bShowMouseCursor = true;
	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	PlayerController->SetInputMode(InputMode);

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	ACameraActor* NewCamera = World->SpawnActor<ACameraActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (!NewCamera)
	{
		Deactivate();
		return false;
	}
	Camera = NewCamera;
	PlayerController->SetViewTarget(NewCamera);
	PlayerController->SetIgnoreMoveInput(true);
	PlayerController->SetIgnoreLookInput(true);

	TSharedRef<SWidget> Root =
		SNew(SBox)
		.Visibility(EVisibility::SelfHitTestInvisible)
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(FMargin(20.0f))
		[
			SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
				[
					SNew(SButton)
						.Text(FText::FromString(TEXT("HIVE-map")))
						.OnClicked(FOnClicked::CreateUObject(this, &AOSRMSScanOverview::OnMapClicked))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 8.0f, 0.0f, 0.0f)
				[
					SNew(SBorder)
						.BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
						.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.65f))
						.Padding(FMargin(10.0f))
						[
							SAssignNew(PanelText, STextBlock)
								.ColorAndOpacity(FLinearColor::White)
						]
				]
		];
	Container = SNew(SWeakWidget).PossiblyNullContent(Root);
	GEngine->GameViewport->AddViewportWidgetContent(Container.ToSharedRef(), 10);

	bActive = true;
	UE_LOG(LogOSRMSScan, Log, TEXT("Overview started. W A S D = move, Q E = height (30 to 100 m), hold right mouse button = look, Shift = faster, scroll = inspect depth."));
	return true;
}

void AOSRMSScanOverview::Deactivate()
{
	// Close the map screen first, if it is open.
	if (UWorld* ScreenWorld = GetWorld())
	{
		for (TActorIterator<AOSRMSMapScreen> It(ScreenWorld); It; ++It)
		{
			It->Close();
		}
	}

	if (GEngine && GEngine->GameViewport && Container.IsValid())
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(Container.ToSharedRef());
	}
	Container.Reset();
	PanelText.Reset();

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
		if (Camera.IsValid() && PlayerController->GetPawn())
		{
			PlayerController->SetViewTarget(PlayerController->GetPawn());
		}
	}
	if (ACameraActor* Cam = Camera.Get())
	{
		Cam->Destroy();
	}
	Camera.Reset();
	bPaused = false;
	if (bActive)
	{
		UE_LOG(LogOSRMSScan, Log, TEXT("Overview stopped."));
	}
	bActive = false;
}

void AOSRMSScanOverview::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Deactivate();
	Super::EndPlay(EndPlayReason);
}

FReply AOSRMSScanOverview::OnMapClicked()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return FReply::Handled();
	}
	AOSRMSMapScreen* Screen = nullptr;
	for (TActorIterator<AOSRMSMapScreen> It(World); It; ++It)
	{
		Screen = *It;
		break;
	}
	if (!Screen)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Screen = World->SpawnActor<AOSRMSMapScreen>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	}
	if (Screen && Screen->Open(this))
	{
		SetPaused(true);
	}
	return FReply::Handled();
}

void AOSRMSScanOverview::SetPaused(bool bInPaused)
{
	bPaused = bInPaused;
	if (Container.IsValid())
	{
		Container->SetVisibility(bPaused ? EVisibility::Collapsed : EVisibility::Visible);
	}
}

void AOSRMSScanOverview::MoveCamera(APlayerController& PlayerController, float DeltaSeconds)
{
	ACameraActor* Cam = Camera.Get();
	if (!Cam)
	{
		return;
	}
	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();

	if (PlayerController.IsInputKeyDown(EKeys::RightMouseButton))
	{
		float DeltaX = 0.0f;
		float DeltaY = 0.0f;
		PlayerController.GetInputMouseDelta(DeltaX, DeltaY);
		YawDegrees += double(DeltaX) * 0.15;
		PitchDownDegrees = FMath::Clamp(PitchDownDegrees - double(DeltaY) * 0.15, 20.0, 90.0);
	}

	FVector Forward;
	FVector Right;
	ComputeFrame(GroundDirection, Forward, Right);

	double Speed = 30.0;
	if (PlayerController.IsInputKeyDown(EKeys::LeftShift)) { Speed *= 3.0; }
	FVector Move = FVector::ZeroVector;
	if (PlayerController.IsInputKeyDown(EKeys::W)) { Move += Forward; }
	if (PlayerController.IsInputKeyDown(EKeys::S)) { Move -= Forward; }
	if (PlayerController.IsInputKeyDown(EKeys::D)) { Move += Right; }
	if (PlayerController.IsInputKeyDown(EKeys::A)) { Move -= Right; }
	if (!Move.IsNearlyZero())
	{
		const FVector Ground = GroundDirection * Voxel.GetSurfaceRadius(GroundDirection);
		GroundDirection = (Ground + Move.GetSafeNormal() * (Speed * double(DeltaSeconds))).GetSafeNormal();
	}
	if (PlayerController.IsInputKeyDown(EKeys::E)) { HeightMeters += 20.0 * double(DeltaSeconds); }
	if (PlayerController.IsInputKeyDown(EKeys::Q)) { HeightMeters -= 20.0 * double(DeltaSeconds); }
	HeightMeters = FMath::Clamp(HeightMeters, ScanViewMinHeight, ScanViewMaxHeight);

	const FVector Up = GroundDirection;
	ComputeFrame(Up, Forward, Right);
	const double Pitch = FMath::DegreesToRadians(PitchDownDegrees);
	const FVector AxisX = Forward * FMath::Cos(Pitch) - Up * FMath::Sin(Pitch);
	const FVector AxisZ = Up * FMath::Cos(Pitch) + Forward * FMath::Sin(Pitch);
	const FVector PositionMeters = Up * (Voxel.GetSurfaceRadius(Up) + HeightMeters);
	Cam->SetActorLocationAndRotation(ScanViewMetersToWorldCm(PositionMeters), FRotationMatrix::MakeFromXZ(AxisX, AxisZ).Rotator());
}

void AOSRMSScanOverview::UpdateInfo(APlayerController& PlayerController)
{
	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	const FOSRMSKnowledge& Know = OSRMSGetKnowledge();

	if (PlayerController.WasInputKeyJustPressed(EKeys::MouseScrollUp) || PlayerController.WasInputKeyJustPressed(EKeys::PageUp))
	{
		InspectDepth = FMath::Min(InspectDepth + 1, 250);
	}
	if (PlayerController.WasInputKeyJustPressed(EKeys::MouseScrollDown) || PlayerController.WasInputKeyJustPressed(EKeys::PageDown))
	{
		InspectDepth = FMath::Max(InspectDepth - 1, 0);
	}

	FString Text = FString::Printf(TEXT("Known blocks %lld"), Know.GetKnownCount());

	FVector Location;
	FVector Direction;
	FOSRMSBlockCoord Hit;
	if (PlayerController.DeprojectMousePositionToWorld(Location, Direction)
		&& AOSRMSAreaSelector::RayHitSolid(Voxel, (Location - OSRMSAsteroidCentreWorldCm()) / 100.0, Direction.GetSafeNormal(), Hit))
	{
		DrawDebugBox(GetWorld(), OSRMSBlockToWorldCm(Hit) + FVector(50.0), FVector(50.0), FColor::Yellow, false, 0.0f, 0, 2.0f);

		const FVector HitCentre(double(Hit.X) + 0.5, double(Hit.Y) + 0.5, double(Hit.Z) + 0.5);
		const FOSRMSBlockCoord Inspect = (InspectDepth == 0)
			? Hit
			: FOSRMSVoxelWorld::WorldMetersToBlock(HitCentre - HitCentre.GetSafeNormal() * double(InspectDepth));
		if (InspectDepth > 0)
		{
			DrawDebugBox(GetWorld(), OSRMSBlockToWorldCm(Inspect) + FVector(50.0), FVector(50.0), FColor::Magenta, false, 0.0f, 0, 2.0f);
		}

		Text += FString::Printf(TEXT("\nCursor block (%d, %d, %d) | %.0f m from the HIVE"), Hit.X, Hit.Y, Hit.Z, FVector::Dist(HitCentre, HiveMeters));
		Text += FString::Printf(TEXT("\nInspected: %d m below (%d, %d, %d)"), InspectDepth, Inspect.X, Inspect.Y, Inspect.Z);

		FOSRMSBlockComposition Comp;
		if (Voxel.GetBlockState(Inspect) != EOSRMSBlockState::Solid)
		{
			Text += TEXT("\nNo solid block here.");
		}
		else if (Know.TryGetComposition(Voxel, Inspect, Comp))
		{
			int32 Amounts[OSRMSVoxelConstants::ResourceCount];
			Comp.GetAmounts(Amounts);
			Text += TEXT("\nKNOWN");
			for (int32 i = 0; i < OSRMSVoxelConstants::ResourceCount; ++i)
			{
				if (Amounts[i] > 0)
				{
					Text += FString::Printf(TEXT("\n  %s %d E"), OSRMSGetResourceName(i), Amounts[i]);
				}
			}
		}
		else
		{
			Text += TEXT("\nUNKNOWN - no data");
		}
	}
	else
	{
		Text += TEXT("\nMove the cursor over the terrain.");
	}

	if (PanelText.IsValid())
	{
		PanelText->SetText(FText::FromString(Text));
	}
}

void AOSRMSScanOverview::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UWorld* World = GetWorld();
	APlayerController* PlayerController = World ? World->GetFirstPlayerController() : nullptr;
	if (!bActive || !PlayerController || bPaused)
	{
		return;
	}
	MoveCamera(*PlayerController, DeltaSeconds);
	UpdateInfo(*PlayerController);
}