#include "OSRMSMapScreen.h"

#include "OSRMSDigger.h"
#include "OSRMSKnowledge.h"
#include "OSRMSRobotPlaceholder.h"
#include "OSRMSScanOverview.h"
#include "OSRMSStartZone.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWeakWidget.h"
#include "Widgets/Text/STextBlock.h"

DEFINE_LOG_CATEGORY_STATIC(LogOSRMSMapScreen, Log, All);

namespace
{
	constexpr int32 MapScreenMapSize = 640;
	constexpr int32 MapScreenCacheRadius = 250;
	constexpr int32 MapScreenCacheSize = 2 * MapScreenCacheRadius + 1;

	const FColor ColOutside(8, 10, 14);
	const FColor ColAir(14, 20, 28);
	const FColor ColRemoved(34, 26, 20);
	const FColor ColPending(40, 46, 54);
	const FColor ColUnknownA(62, 70, 80);
	const FColor ColUnknownB(54, 62, 72);
	const FColor ColRockKnown(112, 102, 92);
	const FColor ColGrid(150, 180, 210);
	const FColor ColHive(200, 220, 240);
	const FColor ColRing(127, 224, 255);
	const FColor ColHover(255, 235, 60);

	struct FMapScreenResource
	{
		int32 Index;
		FColor Colour;
		const TCHAR* Name;
	};

	const FMapScreenResource MapScreenResources[] =
	{
		{ int32(EOSRMSResource::IronOre), FColor(192, 57, 43), TEXT("Iron ore") },
		{ int32(EOSRMSResource::CopperOre), FColor(230, 126, 34), TEXT("Copper ore") },
		{ int32(EOSRMSResource::Carbon), FColor(20, 20, 20), TEXT("Carbon") },
		{ int32(EOSRMSResource::NickelMaterial), FColor(46, 168, 224), TEXT("Nickel") },
		{ int32(EOSRMSResource::TitaniumMinerals), FColor(155, 89, 182), TEXT("Titanium") },
		{ int32(EOSRMSResource::HydratedMinerals), FColor(39, 174, 96), TEXT("Hydrated minerals") },
		{ int32(EOSRMSResource::Uranium), FColor(241, 196, 15), TEXT("Uranium") }
	};

	// The colour of the resource with the largest excess over the background composition; rock grey when there is none.
	FColor ColourForComposition(const FOSRMSBlockComposition& Comp, const int32* Background)
	{
		int32 Amounts[OSRMSVoxelConstants::ResourceCount];
		Comp.GetAmounts(Amounts);
		int32 BestExcess = 0;
		const FMapScreenResource* Best = nullptr;
		for (const FMapScreenResource& Resource : MapScreenResources)
		{
			const int32 Excess = Amounts[Resource.Index] - Background[Resource.Index];
			if (Excess > BestExcess)
			{
				BestExcess = Excess;
				Best = &Resource;
			}
		}
		if (!Best)
		{
			return ColRockKnown;
		}
		const float T = FMath::Clamp(float(BestExcess) / 50.0f, 0.3f, 1.0f);
		auto Lerp = [T](uint8 A, uint8 B) { return uint8(FMath::Clamp(FMath::RoundToInt(float(A) + (float(B) - float(A)) * T), 0, 255)); };
		return FColor(Lerp(ColRockKnown.R, Best->Colour.R), Lerp(ColRockKnown.G, Best->Colour.G), Lerp(ColRockKnown.B, Best->Colour.B));
	}

	void BlendPixel(TArray<FColor>& Pixels, int32 X, int32 Y, const FColor& C, float Alpha)
	{
		if (X < 0 || Y < 0 || X >= MapScreenMapSize || Y >= MapScreenMapSize)
		{
			return;
		}
		FColor& P = Pixels[Y * MapScreenMapSize + X];
		P.R = uint8(FMath::Clamp(FMath::RoundToInt(float(P.R) + (float(C.R) - float(P.R)) * Alpha), 0, 255));
		P.G = uint8(FMath::Clamp(FMath::RoundToInt(float(P.G) + (float(C.G) - float(P.G)) * Alpha), 0, 255));
		P.B = uint8(FMath::Clamp(FMath::RoundToInt(float(P.B) + (float(C.B) - float(P.B)) * Alpha), 0, 255));
	}

	void FillRect(TArray<FColor>& Pixels, int32 X0, int32 Y0, int32 X1, int32 Y1, const FColor& C, float Alpha)
	{
		for (int32 Y = FMath::Min(Y0, Y1); Y <= FMath::Max(Y0, Y1); ++Y)
		{
			for (int32 X = FMath::Min(X0, X1); X <= FMath::Max(X0, X1); ++X)
			{
				BlendPixel(Pixels, X, Y, C, Alpha);
			}
		}
	}

	void OutlineRect(TArray<FColor>& Pixels, int32 X0, int32 Y0, int32 X1, int32 Y1, const FColor& C)
	{
		const int32 MinX = FMath::Min(X0, X1);
		const int32 MaxX = FMath::Max(X0, X1);
		const int32 MinY = FMath::Min(Y0, Y1);
		const int32 MaxY = FMath::Max(Y0, Y1);
		for (int32 X = MinX; X <= MaxX; ++X)
		{
			BlendPixel(Pixels, X, MinY, C, 1.0f);
			BlendPixel(Pixels, X, MaxY, C, 1.0f);
		}
		for (int32 Y = MinY; Y <= MaxY; ++Y)
		{
			BlendPixel(Pixels, MinX, Y, C, 1.0f);
			BlendPixel(Pixels, MaxX, Y, C, 1.0f);
		}
	}
}

AOSRMSMapScreen::AOSRMSMapScreen()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

bool AOSRMSMapScreen::Open(AOSRMSScanOverview* InOverview)
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld() || !GEngine || !GEngine->GameViewport || !InOverview)
	{
		return false;
	}
	if (bOpen)
	{
		Close();
	}
	Overview = InOverview;

	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	const FVector Top(0.0, 0.0, 1.0);
	HiveMeters = Top * Voxel.GetSurfaceRadius(Top);
	for (TActorIterator<AOSRMSStartZone> It(World); It; ++It)
	{
		if (It->IsPlaced())
		{
			HiveMeters = It->GetHiveCentreMeters();
			break;
		}
	}
	HiveBlock = FOSRMSVoxelWorld::WorldMetersToBlock(HiveMeters);
	TopZ = HiveBlock.Z;
	for (int32 Z = HiveBlock.Z + 2; Z > HiveBlock.Z - 20; --Z)
	{
		if (Voxel.GetBlockState(FOSRMSBlockCoord(HiveBlock.X, HiveBlock.Y, Z)) == EOSRMSBlockState::Solid)
		{
			TopZ = Z;
			break;
		}
	}

	DepthBlocks = 0;
	CenterX = HiveMeters.X;
	CenterY = HiveMeters.Y;
	PixelsPerMeter = 2.0;
	bHover = false;
	bPanning = false;
	bPulsing = false;
	LastInfo.Reset();

	CacheColour.SetNumUninitialized(MapScreenCacheSize * MapScreenCacheSize);
	CacheState.Init(255, MapScreenCacheSize * MapScreenCacheSize);
	CacheZ = MIN_int32;
	CacheEditVersion = -1;
	CacheBuiltRows = 0;
	RebuildRow = 0;
	Pixels.SetNumUninitialized(MapScreenMapSize * MapScreenMapSize);

	if (!MapTexture)
	{
		MapTexture = UTexture2D::CreateTransient(MapScreenMapSize, MapScreenMapSize, PF_B8G8R8A8);
		if (!MapTexture)
		{
			return false;
		}
		MapTexture->Filter = TF_Nearest;
		MapTexture->NeverStream = true;
		MapTexture->UpdateResource();
		MapBrush.SetResourceObject(MapTexture);
		MapBrush.DrawAs = ESlateBrushDrawType::Image;
	}

	BuildWidgets();
	bMapDirty = true;
	LastKnownVersion = -1;
	bOpen = true;
	UE_LOG(LogOSRMSMapScreen, Log, TEXT("Map screen opened. Right mouse drag = pan, Ctrl + scroll = zoom, scroll = depth (Shift = 10), Backspace = back."));
	return true;
}

void AOSRMSMapScreen::Close()
{
	if (GEngine && GEngine->GameViewport && Container.IsValid())
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(Container.ToSharedRef());
	}
	Container.Reset();
	MapImage.Reset();
	InfoText.Reset();
	bPulsing = false;
	bPanning = false;
	if (bOpen)
	{
		bOpen = false;
		if (AOSRMSScanOverview* OverviewActor = Overview.Get())
		{
			OverviewActor->SetPaused(false);
		}
		UE_LOG(LogOSRMSMapScreen, Log, TEXT("Map screen closed."));
	}
}

void AOSRMSMapScreen::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Close();
	Super::EndPlay(EndPlayReason);
}

FReply AOSRMSMapScreen::OnScanClicked()
{
	if (!bPulsing)
	{
		StartPulse();
	}
	return FReply::Handled();
}

FReply AOSRMSMapScreen::OnBackClicked()
{
	Close();
	return FReply::Handled();
}

void AOSRMSMapScreen::BuildWidgets()
{
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");

	TSharedRef<SVerticalBox> Legend = SNew(SVerticalBox);
	for (const FMapScreenResource& Resource : MapScreenResources)
	{
		Legend->AddSlot().AutoHeight().Padding(0.0f, 2.0f)
			[
				SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 8.0f, 0.0f)
					[
						SNew(SBox).WidthOverride(14.0f).HeightOverride(14.0f)
							[
								SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor::FromSRGBColor(Resource.Colour))
							]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(FText::FromString(Resource.Name)).ColorAndOpacity(FLinearColor::White)
					]
			];
	}

	TSharedRef<SWidget> Root =
		SNew(SBorder)
		.BorderImage(White)
		.BorderBackgroundColor(FLinearColor(0.04f, 0.06f, 0.08f, 1.0f))
		.Padding(FMargin(20.0f))
		[
			SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("HIVE-MAP"))).ColorAndOpacity(FLinearColor::White)
						]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(SButton).Text(FText::FromString(TEXT("Return")))
								.OnClicked(FOnClicked::CreateUObject(this, &AOSRMSMapScreen::OnBackClicked))
						]
				]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 10.0f, 0.0f, 0.0f)
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(SVerticalBox)
								+ SVerticalBox::Slot().AutoHeight()
								[
									SNew(SBox).WidthOverride(float(MapScreenMapSize)).HeightOverride(float(MapScreenMapSize))
										[
											SAssignNew(MapImage, SImage).Image(&MapBrush)
										]
								]
								+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 10.0f, 0.0f, 0.0f)
								[
									SNew(SHorizontalBox)
										+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 10.0f, 0.0f)
										[
											SNew(SButton).Text(FText::FromString(TEXT("SCAN")))
												.OnClicked(FOnClicked::CreateUObject(this, &AOSRMSMapScreen::OnScanClicked))
										]
										+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 10.0f, 0.0f)
										[
											SNew(SButton).Text(FText::FromString(TEXT("Topdownview")))
										]
										+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 10.0f, 0.0f)
										[
											SNew(SButton).Text(FText::FromString(TEXT("Sideview (9b-3)"))).IsEnabled(false)
										]
										+ SHorizontalBox::Slot().AutoWidth()
										[
											SNew(SButton).Text(FText::FromString(TEXT("Seethrough (9b-3)"))).IsEnabled(false)
										]
								]
						]
					+ SHorizontalBox::Slot().AutoWidth().Padding(20.0f, 0.0f, 0.0f, 0.0f)
						[
							SNew(SVerticalBox)
								+ SVerticalBox::Slot().AutoHeight()
								[
									SNew(SBox).WidthOverride(380.0f).HeightOverride(200.0f)
										[
											SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor(0.09f, 0.13f, 0.18f, 1.0f)).Padding(FMargin(10.0f))
												[
													SNew(STextBlock).Text(FText::FromString(TEXT("Asteroidmap (komt in 9b-2)"))).ColorAndOpacity(FLinearColor(0.6f, 0.7f, 0.8f, 1.0f))
												]
										]
								]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 10.0f, 0.0f, 0.0f)
								[
									SNew(SBox).WidthOverride(380.0f)
										[
											SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor(0.09f, 0.13f, 0.18f, 1.0f)).Padding(FMargin(10.0f))
												[
													SAssignNew(InfoText, STextBlock).ColorAndOpacity(FLinearColor::White).AutoWrapText(true)
												]
										]
								]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 10.0f, 0.0f, 0.0f)
								[
									SNew(SBox).WidthOverride(380.0f)
										[
											SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor(0.09f, 0.13f, 0.18f, 1.0f)).Padding(FMargin(10.0f))
												[
													Legend
												]
										]
								]
						]
				]
		];

	Container = SNew(SWeakWidget).PossiblyNullContent(Root);
	GEngine->GameViewport->AddViewportWidgetContent(Container.ToSharedRef(), 20);
}

void AOSRMSMapScreen::StartPulse()
{
	bPulsing = true;
	PulseTime = 0.0;
	PulsePrevRadius = -1.0;
	PulseRadius = 0.0;
	PulseNewTotal = 0;
	PulseMsTotal = 0.0;
	PulseMsWorst = 0.0;
}

void AOSRMSMapScreen::UpdatePulse(float DeltaSeconds)
{
	if (!bPulsing)
	{
		return;
	}
	PulseTime += double(DeltaSeconds);
	const double T = FMath::Clamp(PulseTime / PulseSeconds, 0.0, 1.0);
	const double Eased = 1.0 - FMath::Square(1.0 - T);
	const double NewRadius = (T >= 1.0) ? ScanRadiusMeters : ScanRadiusMeters * Eased;

	const double Start = FPlatformTime::Seconds();
	PulseNewTotal += OSRMSGetKnowledge().ScanShell(OSRMSGetDebugVoxelWorld(), HiveBlock, PulsePrevRadius, NewRadius);
	const double Ms = (FPlatformTime::Seconds() - Start) * 1000.0;
	PulseMsTotal += Ms;
	PulseMsWorst = FMath::Max(PulseMsWorst, Ms);

	PulsePrevRadius = NewRadius;
	PulseRadius = NewRadius;
	bMapDirty = true;

	if (T >= 1.0)
	{
		bPulsing = false;
		UE_LOG(LogOSRMSMapScreen, Log, TEXT("Scan complete: radius %.0f m, %lld newly known, %lld known in total, scan work %.0f ms in total, worst frame %.1f ms"),
			ScanRadiusMeters, PulseNewTotal, OSRMSGetKnowledge().GetKnownCount(), PulseMsTotal, PulseMsWorst);
	}
}

void AOSRMSMapScreen::UpdateInput(APlayerController& PlayerController)
{
	if (PlayerController.WasInputKeyJustPressed(EKeys::BackSpace))
	{
		Close();
		return;
	}

	bool bInside = false;
	double Px = 0.0;
	double Py = 0.0;
	if (MapImage.IsValid() && FSlateApplication::IsInitialized())
	{
		const FGeometry Geo = MapImage->GetCachedGeometry();
		const auto Local = Geo.AbsoluteToLocal(FSlateApplication::Get().GetCursorPos());
		const auto Size = Geo.GetLocalSize();
		if (Size.X > 1.0 && Size.Y > 1.0)
		{
			Px = double(Local.X) * double(MapScreenMapSize) / double(Size.X);
			Py = double(Local.Y) * double(MapScreenMapSize) / double(Size.Y);
			bInside = Px >= 0.0 && Py >= 0.0 && Px < double(MapScreenMapSize) && Py < double(MapScreenMapSize);
		}
	}

	const bool bRightDown = PlayerController.IsInputKeyDown(EKeys::RightMouseButton);
	if (bRightDown && (bInside || bPanning))
	{
		if (bPanning)
		{
			CenterY -= (Px - LastCursorPx) / PixelsPerMeter;
			CenterX += (Py - LastCursorPy) / PixelsPerMeter;
			CenterX = FMath::Clamp(CenterX, double(HiveBlock.X - MapScreenCacheRadius), double(HiveBlock.X + MapScreenCacheRadius));
			CenterY = FMath::Clamp(CenterY, double(HiveBlock.Y - MapScreenCacheRadius), double(HiveBlock.Y + MapScreenCacheRadius));
			bMapDirty = true;
		}
		bPanning = true;
		LastCursorPx = Px;
		LastCursorPy = Py;
	}
	else
	{
		bPanning = false;
	}

	int32 Wheel = 0;
	if (PlayerController.WasInputKeyJustPressed(EKeys::MouseScrollUp)) { ++Wheel; }
	if (PlayerController.WasInputKeyJustPressed(EKeys::MouseScrollDown)) { --Wheel; }
	if (Wheel != 0)
	{
		const bool bCtrl = PlayerController.IsInputKeyDown(EKeys::LeftControl) || PlayerController.IsInputKeyDown(EKeys::RightControl);
		const bool bShift = PlayerController.IsInputKeyDown(EKeys::LeftShift) || PlayerController.IsInputKeyDown(EKeys::RightShift);
		if (bCtrl)
		{
			PixelsPerMeter = FMath::Clamp(PixelsPerMeter * FMath::Pow(1.25, double(Wheel)), 0.5, 16.0);
		}
		else
		{
			DepthBlocks = FMath::Clamp(DepthBlocks - Wheel * (bShift ? 10 : 1), 0, MapScreenCacheRadius);
		}
		bMapDirty = true;
	}

	const bool bHadHover = bHover;
	const FOSRMSBlockCoord OldHover = HoverBlock;
	if (bInside && !bPanning)
	{
		const double Half = double(MapScreenMapSize) * 0.5;
		HoverBlock = FOSRMSBlockCoord(
			FMath::FloorToInt(CenterX + (Half - Py) / PixelsPerMeter),
			FMath::FloorToInt(CenterY + (Px - Half) / PixelsPerMeter),
			TopZ - DepthBlocks);
		bHover = true;
	}
	else
	{
		bHover = false;
	}
	if (bHover != bHadHover || (bHover && !(HoverBlock == OldHover)))
	{
		bMapDirty = true;
	}
}

void AOSRMSMapScreen::UpdateCache(double BudgetSeconds)
{
	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	const int32 Z = TopZ - DepthBlocks;
	if (Z != CacheZ)
	{
		CacheZ = Z;
		CacheEditVersion = Voxel.GetEditVersion();
		CacheBuiltRows = 0;
		RebuildRow = 0;
		bMapDirty = true;
	}
	else if (Voxel.GetEditVersion() != CacheEditVersion)
	{
		CacheEditVersion = Voxel.GetEditVersion();
		RebuildRow = 0;
	}
	if (RebuildRow >= MapScreenCacheSize)
	{
		return;
	}

	const FOSRMSBlockComposition Background;
	int32 BackgroundAmounts[OSRMSVoxelConstants::ResourceCount];
	Background.GetAmounts(BackgroundAmounts);
	const int64 MaxDistance2 = int64(ScanRadiusMeters + 1.0) * int64(ScanRadiusMeters + 1.0);
	const int32 OriginX = HiveBlock.X - MapScreenCacheRadius;
	const int32 OriginY = HiveBlock.Y - MapScreenCacheRadius;

	const double Start = FPlatformTime::Seconds();
	while (RebuildRow < MapScreenCacheSize && (FPlatformTime::Seconds() - Start) < BudgetSeconds)
	{
		const int32 Ix = RebuildRow;
		const int32 Bx = OriginX + Ix;
		for (int32 Iy = 0; Iy < MapScreenCacheSize; ++Iy)
		{
			const int32 By = OriginY + Iy;
			const FOSRMSBlockCoord Block(Bx, By, Z);
			const EOSRMSBlockState State = Voxel.GetBlockState(Block);
			const int32 Index = Ix * MapScreenCacheSize + Iy;
			CacheState[Index] = static_cast<uint8>(State);
			FColor Colour = ColRockKnown;
			if (State == EOSRMSBlockState::Solid)
			{
				const int64 Dx = int64(Bx) - HiveBlock.X;
				const int64 Dy = int64(By) - HiveBlock.Y;
				const int64 Dz = int64(Z) - HiveBlock.Z;
				if (Dx * Dx + Dy * Dy + Dz * Dz <= MaxDistance2)
				{
					Colour = ColourForComposition(Voxel.GetComposition(Block), BackgroundAmounts);
				}
			}
			CacheColour[Index] = Colour;
		}
		++RebuildRow;
		if (RebuildRow > CacheBuiltRows)
		{
			CacheBuiltRows = RebuildRow;
		}
		bMapDirty = true;
	}
}

void AOSRMSMapScreen::RenderMap()
{
	const FOSRMSKnowledge& Know = OSRMSGetKnowledge();
	const int32 Z = CacheZ;
	const int32 OriginX = HiveBlock.X - MapScreenCacheRadius;
	const int32 OriginY = HiveBlock.Y - MapScreenCacheRadius;
	const double Half = double(MapScreenMapSize) * 0.5;
	const double Ppm = PixelsPerMeter;
	const double Inv = 1.0 / Ppm;

	FOSRMSChunkCoord LastChunk(MAX_int32, MAX_int32, MAX_int32);
	const TArray<uint32>* Bits = nullptr;

	for (int32 Py = 0; Py < MapScreenMapSize; ++Py)
	{
		const int32 Bx = FMath::FloorToInt(CenterX + (Half - (double(Py) + 0.5)) * Inv);
		const int32 Ix = Bx - OriginX;
		for (int32 Px = 0; Px < MapScreenMapSize; ++Px)
		{
			const int32 By = FMath::FloorToInt(CenterY + ((double(Px) + 0.5) - Half) * Inv);
			const int32 Iy = By - OriginY;
			FColor Colour = ColOutside;
			if (Ix >= 0 && Ix < MapScreenCacheSize && Iy >= 0 && Iy < MapScreenCacheSize)
			{
				if (Ix >= CacheBuiltRows)
				{
					Colour = ColPending;
				}
				else
				{
					const int32 Index = Ix * MapScreenCacheSize + Iy;
					const uint8 State = CacheState[Index];
					if (State == static_cast<uint8>(EOSRMSBlockState::Outside))
					{
						Colour = ColAir;
					}
					else if (State == static_cast<uint8>(EOSRMSBlockState::Removed))
					{
						Colour = ColRemoved;
					}
					else
					{
						const FOSRMSBlockCoord Block(Bx, By, Z);
						const FOSRMSChunkCoord Chunk = FOSRMSChunkCoord::FromBlock(Block);
						if (!(Chunk == LastChunk))
						{
							LastChunk = Chunk;
							Bits = Know.GetChunkBits(Chunk);
						}
						bool bKnown = false;
						if (Bits && Bits->Num() > 0)
						{
							const int32 BitIndex = FOSRMSKnowledge::BlockBitIndex(Block);
							bKnown = ((*Bits)[BitIndex >> 5] & (1u << (BitIndex & 31))) != 0;
						}
						Colour = bKnown ? CacheColour[Index] : (((Bx + By) & 1) ? ColUnknownA : ColUnknownB);
					}
				}
			}
			Pixels[Py * MapScreenMapSize + Px] = Colour;
		}
	}

	auto ToPx = [&](double MetersY) { return Half + (MetersY - CenterY) * Ppm; };
	auto ToPy = [&](double MetersX) { return Half - (MetersX - CenterX) * Ppm; };

	auto GridPass = [&](double Spacing, float Alpha)
		{
			const double YMin = CenterY - Half / Ppm;
			const double YMax = CenterY + Half / Ppm;
			for (double V = FMath::CeilToDouble(YMin / Spacing) * Spacing; V <= YMax; V += Spacing)
			{
				const int32 X = FMath::FloorToInt(ToPx(V));
				for (int32 Y = 0; Y < MapScreenMapSize; ++Y) { BlendPixel(Pixels, X, Y, ColGrid, Alpha); }
			}
			const double XMin = CenterX - Half / Ppm;
			const double XMax = CenterX + Half / Ppm;
			for (double V = FMath::CeilToDouble(XMin / Spacing) * Spacing; V <= XMax; V += Spacing)
			{
				const int32 Y = FMath::FloorToInt(ToPy(V));
				for (int32 X = 0; X < MapScreenMapSize; ++X) { BlendPixel(Pixels, X, Y, ColGrid, Alpha); }
			}
		};
	if (Ppm >= 8.0)
	{
		GridPass(1.0, 0.10f);
		GridPass(10.0, 0.28f);
	}
	else if (Ppm >= 1.5)
	{
		GridPass(10.0, 0.25f);
	}
	else
	{
		GridPass(50.0, 0.25f);
	}

	// HIVE footprint (5 m long along X, 3 m wide along Y).
	{
		const int32 X0 = FMath::FloorToInt(ToPx(HiveMeters.Y - 1.5));
		const int32 X1 = FMath::CeilToInt(ToPx(HiveMeters.Y + 1.5));
		const int32 Y0 = FMath::FloorToInt(ToPy(HiveMeters.X + 2.5));
		const int32 Y1 = FMath::CeilToInt(ToPy(HiveMeters.X - 2.5));
		FillRect(Pixels, X0, Y0, X1, Y1, ColHive, 0.55f);
		OutlineRect(Pixels, X0, Y0, X1, Y1, FColor::White);
	}

	// Robots.
	if (UWorld* World = GetWorld())
	{
		const FVector CentreCm = OSRMSAsteroidCentreWorldCm();
		for (TActorIterator<AOSRMSDigger> It(World); It; ++It)
		{
			const FVector M = (It->GetActorLocation() - CentreCm) / 100.0;
			const int32 X = FMath::RoundToInt(ToPx(M.Y));
			const int32 Y = FMath::RoundToInt(ToPy(M.X));
			FillRect(Pixels, X - 2, Y - 2, X + 2, Y + 2, FColor(255, 160, 40), 1.0f);
		}
		for (TActorIterator<AOSRMSRobotPlaceholder> It(World); It; ++It)
		{
			const FVector M = (It->GetActorLocation() - CentreCm) / 100.0;
			if (FVector::Dist(M, HiveMeters) < 3.0)
			{
				continue;
			}
			const int32 X = FMath::RoundToInt(ToPx(M.Y));
			const int32 Y = FMath::RoundToInt(ToPy(M.X));
			FillRect(Pixels, X - 2, Y - 2, X + 2, Y + 2, FColor(120, 200, 255), 1.0f);
		}
	}

	// Scan pulse: the cross-section of the growing sphere at this layer.
	if (bPulsing)
	{
		const double Dz = (double(Z) + 0.5) - HiveMeters.Z;
		const double RingMeters = FMath::Sqrt(FMath::Max(0.0, PulseRadius * PulseRadius - Dz * Dz));
		if (RingMeters > 0.5)
		{
			const double RingPx = RingMeters * Ppm;
			const double Cx = ToPx(HiveMeters.Y);
			const double Cy = ToPy(HiveMeters.X);
			const int32 Steps = FMath::Clamp(int32(RingPx * 6.5), 64, 4000);
			for (int32 i = 0; i < Steps; ++i)
			{
				const double Angle = 2.0 * UE_DOUBLE_PI * double(i) / double(Steps);
				const int32 X = FMath::RoundToInt(Cx + FMath::Cos(Angle) * RingPx);
				const int32 Y = FMath::RoundToInt(Cy + FMath::Sin(Angle) * RingPx);
				FillRect(Pixels, X, Y, X + 1, Y + 1, ColRing, 0.9f);
			}
		}
	}

	if (bHover)
	{
		OutlineRect(Pixels,
			FMath::FloorToInt(ToPx(double(HoverBlock.Y))), FMath::FloorToInt(ToPy(double(HoverBlock.X + 1))),
			FMath::FloorToInt(ToPx(double(HoverBlock.Y + 1))), FMath::FloorToInt(ToPy(double(HoverBlock.X))), ColHover);
	}

	if (MapTexture && MapTexture->GetPlatformData() && MapTexture->GetPlatformData()->Mips.Num() > 0)
	{
		FTexture2DMipMap& Mip = MapTexture->GetPlatformData()->Mips[0];
		void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Data, Pixels.GetData(), Pixels.Num() * sizeof(FColor));
		Mip.BulkData.Unlock();
		MapTexture->UpdateResource();
	}
}

void AOSRMSMapScreen::UpdateInfoText()
{
	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	const FOSRMSKnowledge& Know = OSRMSGetKnowledge();

	const double Latitude = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(HiveMeters.Z / FMath::Max(HiveMeters.Size(), 1.0), -1.0, 1.0)));
	const double Longitude = FMath::RadiansToDegrees(FMath::Atan2(HiveMeters.Y, HiveMeters.X));
	const double Spacing = (PixelsPerMeter >= 8.0) ? 1.0 : (PixelsPerMeter >= 1.5 ? 10.0 : 50.0);

	FString Text;
	Text += FString::Printf(TEXT("Depth: %d m below the surface (layer Z %d)\n"), DepthBlocks, CacheZ);
	Text += FString::Printf(TEXT("Zoom: %.1f px/m | grid %.0f m\n"), PixelsPerMeter, Spacing);
	Text += FString::Printf(TEXT("HIVE: latitude %.1f, longitude %.1f\n"), Latitude, Longitude);
	Text += FString::Printf(TEXT("Scan: %s | radius %.0f m | known blocks %lld\n"),
		bPulsing ? TEXT("running") : (Know.GetKnownCount() > 0 ? TEXT("done") : TEXT("not done yet")), ScanRadiusMeters, Know.GetKnownCount());
	if (CacheBuiltRows < MapScreenCacheSize && RebuildRow < MapScreenCacheSize)
	{
		Text += TEXT("Map layer is being built...\n");
	}

	Text += TEXT("\n");
	if (bHover)
	{
		Text += FString::Printf(TEXT("Cursor block (%d, %d, %d)\n"), HoverBlock.X, HoverBlock.Y, HoverBlock.Z);
		FOSRMSBlockComposition Comp;
		const EOSRMSBlockState State = Voxel.GetBlockState(HoverBlock);
		if (State == EOSRMSBlockState::Outside)
		{
			Text += TEXT("Empty space");
		}
		else if (State == EOSRMSBlockState::Removed)
		{
			Text += TEXT("Dug out");
		}
		else if (Know.TryGetComposition(Voxel, HoverBlock, Comp))
		{
			int32 Amounts[OSRMSVoxelConstants::ResourceCount];
			Comp.GetAmounts(Amounts);
			Text += TEXT("KNOWN");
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
			Text += TEXT("UNKNOWN - no data");
		}
	}
	else
	{
		Text += TEXT("Move the cursor over the map.");
	}

	if (InfoText.IsValid() && Text != LastInfo)
	{
		LastInfo = Text;
		InfoText->SetText(FText::FromString(Text));
	}
}

void AOSRMSMapScreen::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UWorld* World = GetWorld();
	APlayerController* PlayerController = World ? World->GetFirstPlayerController() : nullptr;
	if (!bOpen || !PlayerController)
	{
		return;
	}

	UpdateInput(*PlayerController);
	if (!bOpen)
	{
		return;
	}
	UpdatePulse(DeltaSeconds);
	UpdateCache(0.006);

	const int32 KnownVersion = OSRMSGetKnowledge().GetVersion();
	if (KnownVersion != LastKnownVersion)
	{
		LastKnownVersion = KnownVersion;
		bMapDirty = true;
	}
	if (bMapDirty)
	{
		bMapDirty = false;
		RenderMap();
	}
	UpdateInfoText();
}