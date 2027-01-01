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
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Materials/MaterialInterface.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/SOverlay.h"

DEFINE_LOG_CATEGORY_STATIC(LogOSRMSMapScreen, Log, All);

namespace
{
	int32 GMapWidth = 1024;
	int32 GMapHeight = 640;
	constexpr int32 MapScreenMaxWidth = 2048;
	constexpr int32 MapScreenMaxHeight = 1200;
	constexpr int32 MapScreenCacheRadius = 250;
	constexpr int32 MapScreenCacheSize = 2 * MapScreenCacheRadius + 1;
	constexpr int32 MapTileShift = 7;
	constexpr int32 MapTileSize = 1 << MapTileShift;
	constexpr int32 MapTileMask = MapTileSize - 1;
	constexpr int32 MapMaxLevel = 5;
	constexpr int32 MapMaxTiles = 600;
	constexpr int32 AsteroidMapSize = 200;
	constexpr int32 AsteroidOutlineSamples = 720;

	const FColor ColOutside(8, 10, 14);
	const FColor ColAir(14, 20, 28, 0);
	const FLinearColor StarTint(0.7f, 0.78f, 0.9f, 1.0f);
	const TCHAR* const StarMaterialPath = TEXT("/Game/Starter-asteroid/Materials/M_StarSky.M_StarSky");
	const FColor ColRemoved(34, 26, 20);
	const FColor ColPending(40, 46, 54);
	const FColor ColUnknownA(62, 70, 80);
	const FColor ColUnknownB(54, 62, 72);
	const FColor ColUnknown(56, 64, 76);
	const FColor ColSurface(190, 205, 225);
	const FColor ColFilteredOut(64, 60, 56);
	const FColor ColLabel(220, 235, 250);
	const FColor ColRockKnown(112, 102, 92);
	const FColor ColGrid(150, 180, 210);
	const FColor ColHive(200, 220, 240);
	const FColor ColRing(127, 224, 255);
	const FColor ColHover(255, 235, 60);
	const FColor ColAsteroidBackground(8, 10, 14);
	const FColor ColAsteroidBody(54, 62, 72);
	const FColor ColAsteroidEdge(150, 180, 210);
	const FColor ColAsteroidGrid(110, 140, 170);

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
	FColor ColourForComposition(const FOSRMSBlockComposition& Comp, const int32* Background, uint8* OutResource = nullptr)
	{
		if (OutResource)
		{
			*OutResource = 255;
		}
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
		if (OutResource)
		{
			*OutResource = uint8(Best->Index);
		}
		const float T = FMath::Clamp(float(BestExcess) / 50.0f, 0.3f, 1.0f);
		auto Lerp = [T](uint8 A, uint8 B) { return uint8(FMath::Clamp(FMath::RoundToInt(float(A) + (float(B) - float(A)) * T), 0, 255)); };
		return FColor(Lerp(ColRockKnown.R, Best->Colour.R), Lerp(ColRockKnown.G, Best->Colour.G), Lerp(ColRockKnown.B, Best->Colour.B));
	}

	void BlendPixel(TArray<FColor>& Pixels, int32 X, int32 Y, const FColor& C, float Alpha)
	{
		if (X < 0 || Y < 0 || X >= GMapWidth || Y >= GMapHeight)
		{
			return;
		}
		FColor& P = Pixels[Y * GMapWidth + X];
		P.R = uint8(FMath::Clamp(FMath::RoundToInt(float(P.R) + (float(C.R) - float(P.R)) * Alpha), 0, 255));
		P.G = uint8(FMath::Clamp(FMath::RoundToInt(float(P.G) + (float(C.G) - float(P.G)) * Alpha), 0, 255));
		P.B = uint8(FMath::Clamp(FMath::RoundToInt(float(P.B) + (float(C.B) - float(P.B)) * Alpha), 0, 255));
		P.A = uint8(FMath::Max<int32>(P.A, FMath::RoundToInt(Alpha * 255.0f)));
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

	double MapGridSpacing(double Ppm)
	{
		static const double Steps[] = { 1.0, 5.0, 10.0, 50.0, 100.0, 500.0, 1000.0, 5000.0 };
		for (const double S : Steps)
		{
			if (S * Ppm >= 60.0)
			{
				return S;
			}
		}
		return 5000.0;
	}

	// Block for a cell of the map: Row is the vertical axis of the map, Col the horizontal axis.
	// Axis 0: top view (Row = X, Col = Y, Plane = Z). Axis 1: north-south section (Row = Z, Col = X, Plane = Y).
	// Axis 2: east-west section (Row = Z, Col = Y, Plane = X).
	FOSRMSBlockCoord MapCellBlock(int32 Axis, int32 Plane, int32 Row, int32 Col)
	{
		if (Axis == 1)
		{
			return FOSRMSBlockCoord(Col, Plane, Row);
		}
		if (Axis == 2)
		{
			return FOSRMSBlockCoord(Plane, Col, Row);
		}
		return FOSRMSBlockCoord(Row, Col, Plane);
	}

	// 3 x 5 pixel glyphs; bit 4 is the left column.
	const uint8* MapGlyph(TCHAR C)
	{
		static const uint8 Digits[10][5] =
		{
			{ 7, 5, 5, 5, 7 },{ 2, 6, 2, 2, 7 },{ 7, 1, 7, 4, 7 },{ 7, 1, 7, 1, 7 },{ 5, 5, 7, 1, 1 },
			{ 7, 4, 7, 1, 7 },{ 7, 4, 7, 5, 7 },{ 7, 1, 1, 1, 1 },{ 7, 5, 7, 5, 7 },{ 7, 5, 7, 1, 7 }
		};
		static const uint8 GMinus[5] = { 0, 0, 7, 0, 0 };
		static const uint8 GM[5] = { 0, 7, 7, 5, 5 };
		static const uint8 GK[5] = { 5, 5, 6, 5, 5 };
		static const uint8 GN[5] = { 5, 7, 7, 5, 5 };
		static const uint8 GE[5] = { 7, 4, 6, 4, 7 };
		static const uint8 GS[5] = { 3, 4, 2, 1, 6 };
		static const uint8 GW[5] = { 5, 5, 7, 7, 5 };
		static const uint8 GD[5] = { 6, 5, 5, 5, 6 };
		static const uint8 GU[5] = { 5, 5, 5, 5, 7 };
		if (C >= TEXT('0') && C <= TEXT('9'))
		{
			return Digits[C - TEXT('0')];
		}
		switch (C)
		{
		case TEXT('-'): return GMinus;
		case TEXT('m'): return GM;
		case TEXT('k'): return GK;
		case TEXT('N'): return GN;
		case TEXT('E'): return GE;
		case TEXT('S'): return GS;
		case TEXT('W'): return GW;
		case TEXT('D'): return GD;
		case TEXT('U'): return GU;
		default: return nullptr;
		}
	}

	void SetMapPixel(TArray<FColor>& Pixels, int32 X, int32 Y, const FColor& C)
	{
		if (X >= 0 && Y >= 0 && X < GMapWidth && Y < GMapHeight)
		{
			Pixels[Y * GMapWidth + X] = C;
		}
	}

	void DrawMapTextPass(TArray<FColor>& Pixels, int32 X, int32 Y, const FString& Text, const FColor& Colour, int32 Scale)
	{
		int32 CursorX = X;
		for (int32 i = 0; i < Text.Len(); ++i)
		{
			if (const uint8* Rows = MapGlyph(Text[i]))
			{
				for (int32 Row = 0; Row < 5; ++Row)
				{
					for (int32 Col = 0; Col < 3; ++Col)
					{
						if (Rows[Row] & (4 >> Col))
						{
							for (int32 Sy = 0; Sy < Scale; ++Sy)
							{
								for (int32 Sx = 0; Sx < Scale; ++Sx)
								{
									SetMapPixel(Pixels, CursorX + Col * Scale + Sx, Y + Row * Scale + Sy, Colour);
								}
							}
						}
					}
				}
			}
			CursorX += 4 * Scale;
		}
	}

	int32 MapTextWidth(const FString& Text, int32 Scale)
	{
		return FMath::Max(0, Text.Len() * 4 * Scale - Scale);
	}

	void DrawMapText(TArray<FColor>& Pixels, int32 X, int32 Y, const FString& Text, const FColor& Colour, int32 Scale)
	{
		DrawMapTextPass(Pixels, X + 1, Y + 1, Text, FColor(0, 0, 0), Scale);
		DrawMapTextPass(Pixels, X, Y, Text, Colour, Scale);
	}

	void DrawCompass(TArray<FColor>& Pixels)
	{
		const int32 Cx = GMapWidth - 64;
		const int32 Cy = 72;
		FillRect(Pixels, Cx - 52, Cy - 56, Cx + 52, Cy + 56, FColor(4, 6, 10), 0.6f);
		FillRect(Pixels, Cx, Cy - 32, Cx, Cy + 32, FColor::White, 0.9f);
		FillRect(Pixels, Cx - 32, Cy, Cx + 32, Cy, FColor::White, 0.9f);
		for (int32 i = 0; i < 6; ++i)
		{
			FillRect(Pixels, Cx - i, Cy - 32 + i, Cx + i, Cy - 32 + i, FColor(255, 80, 60), 1.0f);
		}
		DrawMapText(Pixels, Cx - 3, Cy - 52, TEXT("N"), FColor::White, 2);
		DrawMapText(Pixels, Cx - 3, Cy + 38, TEXT("S"), FColor::White, 2);
		DrawMapText(Pixels, Cx + 36, Cy - 5, TEXT("E"), FColor::White, 2);
		DrawMapText(Pixels, Cx - 42, Cy - 5, TEXT("W"), FColor::White, 2);
	}

	void DrawSideCompass(TArray<FColor>& Pixels, TCHAR LeftLetter, TCHAR RightLetter)
	{
		const int32 Cx = GMapWidth - 64;
		const int32 Cy = 44;
		FillRect(Pixels, Cx - 52, Cy - 36, Cx + 52, Cy + 36, FColor(4, 6, 10), 0.6f);
		FillRect(Pixels, Cx - 32, Cy, Cx + 32, Cy, FColor::White, 0.9f);
		FillRect(Pixels, Cx, Cy - 22, Cx, Cy + 22, FColor::White, 0.9f);
		for (int32 i = 0; i < 6; ++i)
		{
			FillRect(Pixels, Cx + 32 - i, Cy - i, Cx + 32 - i, Cy + i, FColor(255, 80, 60), 1.0f);
		}
		DrawMapText(Pixels, Cx - 46, Cy - 5, FString::Chr(LeftLetter), FColor::White, 2);
		DrawMapText(Pixels, Cx + 40, Cy - 5, FString::Chr(RightLetter), FColor::White, 2);
		DrawMapText(Pixels, Cx - 3, Cy - 34, TEXT("U"), FColor::White, 2);
		DrawMapText(Pixels, Cx - 3, Cy + 24, TEXT("D"), FColor::White, 2);
	}

	void DrawScaleBar(TArray<FColor>& Pixels, double Ppm)
	{
		static const double Lengths[] = { 1.0, 5.0, 10.0, 50.0, 100.0, 500.0, 1000.0, 5000.0 };
		double Length = Lengths[0];
		for (const double L : Lengths)
		{
			if (L * Ppm <= 200.0)
			{
				Length = L;
			}
		}
		const int32 BarPx = FMath::Max(2, FMath::RoundToInt(Length * Ppm));
		const FString Label = (Length >= 1000.0)
			? FString::Printf(TEXT("%d km"), int32(Length / 1000.0))
			: FString::Printf(TEXT("%d m"), int32(Length));
		const int32 X0 = 20;
		const int32 Y0 = GMapHeight - 24;
		const int32 PanelWidth = FMath::Max(BarPx, MapTextWidth(Label, 2));
		FillRect(Pixels, X0 - 8, Y0 - 26, X0 + PanelWidth + 8, Y0 + 8, FColor(4, 6, 10), 0.6f);
		FillRect(Pixels, X0, Y0, X0 + BarPx, Y0 + 2, FColor::White, 1.0f);
		FillRect(Pixels, X0, Y0 - 5, X0, Y0 + 2, FColor::White, 1.0f);
		FillRect(Pixels, X0 + BarPx, Y0 - 5, X0 + BarPx, Y0 + 2, FColor::White, 1.0f);
		DrawMapText(Pixels, X0, Y0 - 22, Label, FColor::White, 2);
	}

	void BlendAsteroidPixel(TArray<FColor>& Pixels, int32 X, int32 Y, const FColor& C, float Alpha)
	{
		if (X < 0 || Y < 0 || X >= AsteroidMapSize || Y >= AsteroidMapSize)
		{
			return;
		}
		FColor& P = Pixels[Y * AsteroidMapSize + X];
		P.R = uint8(FMath::Clamp(FMath::RoundToInt(float(P.R) + (float(C.R) - float(P.R)) * Alpha), 0, 255));
		P.G = uint8(FMath::Clamp(FMath::RoundToInt(float(P.G) + (float(C.G) - float(P.G)) * Alpha), 0, 255));
		P.B = uint8(FMath::Clamp(FMath::RoundToInt(float(P.B) + (float(C.B) - float(P.B)) * Alpha), 0, 255));
	}

	void DrawAsteroidLine(TArray<FColor>& Pixels, double X0, double Y0, double X1, double Y1, const FColor& C, float Alpha)
	{
		const double Length = FMath::Max(FMath::Abs(X1 - X0), FMath::Abs(Y1 - Y0));
		const int32 Steps = FMath::Max(1, FMath::CeilToInt(Length));
		for (int32 i = 0; i <= Steps; ++i)
		{
			const double T = double(i) / double(Steps);
			BlendAsteroidPixel(Pixels, FMath::RoundToInt(X0 + (X1 - X0) * T), FMath::RoundToInt(Y0 + (Y1 - Y0) * T), C, Alpha);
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

	Tiles.Empty();
	PendingTiles.Reset();
	FrameCounter = 0;
	CurrentZ = TopZ;
	CurrentLevel = 0;
	MapBoundBlocks = FMath::CeilToInt(Voxel.GetMaxSurfaceRadius()) + 2;
	FilterResource = -1;
	ViewMode = EOSRMSMapView::TopDown;
	SideAxis = 1;
	MaxDepthBlocks = FMath::Max(0, TopZ + FMath::CeilToInt(Voxel.GetMaxSurfaceRadius()));

	LoadStarTexture();
	if (!ResizeMap(GMapWidth, GMapHeight))
	{
		return false;
	}

	if (!AsteroidTexture)
	{
		AsteroidTexture = UTexture2D::CreateTransient(AsteroidMapSize, AsteroidMapSize, PF_B8G8R8A8);
		if (!AsteroidTexture)
		{
			return false;
		}
		AsteroidTexture->Filter = TF_Nearest;
		AsteroidTexture->NeverStream = true;
		AsteroidTexture->UpdateResource();
		AsteroidBrush.SetResourceObject(AsteroidTexture);
		AsteroidBrush.DrawAs = ESlateBrushDrawType::Image;
	}
	BuildAsteroidBase();

	BuildWidgets();
	bMapDirty = true;
	LastKnownVersion = -1;
	bOpen = true;
	UE_LOG(LogOSRMSMapScreen, Log, TEXT("Map screen opened. Right mouse drag = pan, Ctrl + scroll = zoom, scroll = depth (Shift = 10), Backspace = back."));
	UpdateStarRegion();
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
	Tiles.Empty();
	PendingTiles.Reset();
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

void AOSRMSMapScreen::LoadStarTexture()
{
	if (StarTexture)
	{
		return;
	}
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, StarMaterialPath, nullptr, LOAD_NoWarn);
	if (!Material)
	{
		UE_LOG(LogOSRMSMapScreen, Warning, TEXT("Star material %s not found; the map has no star background."), StarMaterialPath);
		return;
	}
	TArray<UTexture*> Textures;
	Material->GetUsedTextures(Textures);
	for (UTexture* Texture : Textures)
	{
		if (UTexture2D* Texture2D = Cast<UTexture2D>(Texture))
		{
			StarTexture = Texture2D;
			break;
		}
	}
	if (!StarTexture)
	{
		UE_LOG(LogOSRMSMapScreen, Warning, TEXT("No texture found in %s; the map has no star background."), StarMaterialPath);
		return;
	}
	StarBrush.SetResourceObject(StarTexture);
	StarBrush.DrawAs = ESlateBrushDrawType::Image;
	UE_LOG(LogOSRMSMapScreen, Log, TEXT("Star texture for the map: %s"), *StarTexture->GetName());
}

// Shows a quarter of the panorama, with the aspect ratio of the map (the panorama is 2:1).
void AOSRMSMapScreen::UpdateStarRegion()
{
	const float AspectHeightOverWidth = float(GMapHeight) / float(FMath::Max(GMapWidth, 1));
	const float RegionWidth = 0.25f;
	const float RegionHeight = FMath::Clamp(RegionWidth * 2.0f * AspectHeightOverWidth, 0.05f, 0.95f);
	const float U0 = 0.30f;
	const float V0 = 0.5f - RegionHeight * 0.5f;
	StarBrush.SetUVRegion(FBox2f(FVector2f(U0, V0), FVector2f(U0 + RegionWidth, V0 + RegionHeight)));
}

FReply AOSRMSMapScreen::OnTopViewClicked()
{
	SetViewMode(EOSRMSMapView::TopDown);
	return FReply::Handled();
}

FReply AOSRMSMapScreen::OnSideViewClicked()
{
	SetViewMode(EOSRMSMapView::Side);
	return FReply::Handled();
}

void AOSRMSMapScreen::SetViewMode(EOSRMSMapView NewMode)
{
	if (NewMode == ViewMode)
	{
		return;
	}
	if (NewMode == EOSRMSMapView::Side)
	{
		// The section goes through the centre of the map.
		if (SideAxis == 1)
		{
			SidePlane = FMath::FloorToInt(CenterY);
			SideCenterH = CenterX;
		}
		else
		{
			SidePlane = FMath::FloorToInt(CenterX);
			SideCenterH = CenterY;
		}
		SideCenterZ = double(TopZ - DepthBlocks) + 0.5;
	}
	else
	{
		if (SideAxis == 1)
		{
			CenterX = SideCenterH;
			CenterY = double(SidePlane) + 0.5;
		}
		else
		{
			CenterY = SideCenterH;
			CenterX = double(SidePlane) + 0.5;
		}
	}
	ViewMode = NewMode;
	bHover = false;
	bMapDirty = true;
}

void AOSRMSMapScreen::ToggleSideAxis()
{
	if (ViewMode == EOSRMSMapView::Side)
	{
		// Rotate the section around the point where the two planes cross.
		const int32 NewPlane = FMath::FloorToInt(SideCenterH);
		SideCenterH = double(SidePlane) + 0.5;
		SidePlane = NewPlane;
	}
	SideAxis = (SideAxis == 1) ? 2 : 1;
	bHover = false;
	bMapDirty = true;
}

FReply AOSRMSMapScreen::OnResourceClicked(int32 ResourceIndex)
{
	FilterResource = (FilterResource == ResourceIndex) ? -1 : ResourceIndex;
	bMapDirty = true;
	return FReply::Handled();
}

void AOSRMSMapScreen::BuildWidgets()
{
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
	const FLinearColor PanelColour(0.09f, 0.13f, 0.18f, 1.0f);

	TSharedRef<SVerticalBox> Legend = SNew(SVerticalBox);
	Legend->AddSlot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("Resources (click to filter)"))).ColorAndOpacity(FLinearColor(0.6f, 0.7f, 0.8f, 1.0f))
		];
	for (const FMapScreenResource& Resource : MapScreenResources)
	{
		Legend->AddSlot().AutoHeight().Padding(0.0f, 2.0f)
			[
				SNew(SButton)
					.ContentPadding(FMargin(4.0f, 2.0f))
					.OnClicked(FOnClicked::CreateUObject(this, &AOSRMSMapScreen::OnResourceClicked, Resource.Index))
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
					]
			];
	}
	Legend->AddSlot().AutoHeight().Padding(0.0f, 10.0f, 0.0f, 4.0f)
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("Map"))).ColorAndOpacity(FLinearColor(0.6f, 0.7f, 0.8f, 1.0f))
		];
	auto AddSymbol = [&](const FColor& Colour, const TCHAR* Name)
		{
			Legend->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 8.0f, 0.0f)
						[
							SNew(SBox).WidthOverride(14.0f).HeightOverride(14.0f)
								[
									SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor::FromSRGBColor(Colour))
								]
						]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
						[
							SNew(STextBlock).Text(FText::FromString(Name)).ColorAndOpacity(FLinearColor::White)
						]
				];
		};
	AddSymbol(ColUnknown, TEXT("Unknown (no data)"));
	AddSymbol(ColRockKnown, TEXT("Known rock"));
	AddSymbol(ColFilteredOut, TEXT("Known, filtered out"));
	AddSymbol(ColRemoved, TEXT("Dug out"));
	AddSymbol(FColor(14, 20, 28), TEXT("Outside (space)"));
	AddSymbol(ColSurface, TEXT("Surface edge"));
	AddSymbol(ColRing, TEXT("Scan range"));
	AddSymbol(ColHive, TEXT("HIVE"));
	AddSymbol(FColor(255, 160, 40), TEXT("Digger"));
	AddSymbol(FColor(120, 200, 255), TEXT("Other robot"));

	TSharedRef<SWidget> Rail =
		SNew(SBox).WidthOverride(240.0f)
		[
			SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor(0.07f, 0.10f, 0.14f, 1.0f)).Padding(FMargin(12.0f))
				[
					SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("HIVE"))).ColorAndOpacity(FLinearColor::White)
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 12.0f, 0.0f, 0.0f)
						[
							SNew(SButton).Text(FText::FromString(TEXT("Map"))).ButtonColorAndOpacity(FLinearColor(0.2f, 0.45f, 0.7f, 1.0f))
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 8.0f, 0.0f, 0.0f)
						[
							SNew(SButton).Text(FText::FromString(TEXT("Research"))).IsEnabled(false)
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 8.0f, 0.0f, 0.0f)
						[
							SNew(SButton).Text(FText::FromString(TEXT("Production"))).IsEnabled(false)
						]
						+ SVerticalBox::Slot().FillHeight(1.0f)
						[
							SNew(SSpacer)
						]
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(SButton).Text(FText::FromString(TEXT("Return")))
								.OnClicked(FOnClicked::CreateUObject(this, &AOSRMSMapScreen::OnBackClicked))
						]
				]
		];

	TSharedRef<SWidget> MapPage =
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.0f)
		[
			SNew(SVerticalBox)
				+ SVerticalBox::Slot().FillHeight(1.0f)
				[
					SNew(SOverlay)
						+ SOverlay::Slot()
						[
							SNew(SImage).Image(&StarBrush).ColorAndOpacity(StarTint)
						]
						+ SOverlay::Slot()
						[
							SAssignNew(MapImage, SImage).Image(&MapBrush)
						]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 10.0f, 0.0f, 0.0f)
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 10.0f, 0.0f)
						[
							SNew(SButton).Text(FText::FromString(TEXT("Scan area")))
								.OnClicked(FOnClicked::CreateUObject(this, &AOSRMSMapScreen::OnScanClicked))
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 10.0f, 0.0f)
						[
							SNew(SButton).Text(FText::FromString(TEXT("Topdownview")))
								.ButtonColorAndOpacity_Lambda([this]() { return FSlateColor(ViewMode == EOSRMSMapView::TopDown ? FLinearColor(0.2f, 0.45f, 0.7f, 1.0f) : FLinearColor::White); })
								.OnClicked(FOnClicked::CreateUObject(this, &AOSRMSMapScreen::OnTopViewClicked))
						]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(SButton).Text(FText::FromString(TEXT("Sideview")))
								.ButtonColorAndOpacity_Lambda([this]() { return FSlateColor(ViewMode == EOSRMSMapView::Side ? FLinearColor(0.2f, 0.45f, 0.7f, 1.0f) : FLinearColor::White); })
								.OnClicked(FOnClicked::CreateUObject(this, &AOSRMSMapScreen::OnSideViewClicked))
						]
				]
		]
	+ SHorizontalBox::Slot().AutoWidth().Padding(20.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SBox).WidthOverride(380.0f)
				[
					SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(SBox).HeightOverride(200.0f)
								[
									SNew(SBorder).BorderImage(White).BorderBackgroundColor(PanelColour).Padding(FMargin(0.0f))
										[
											SNew(SHorizontalBox)
												+ SHorizontalBox::Slot().AutoWidth()
												[
													SNew(SBox).WidthOverride(float(AsteroidMapSize)).HeightOverride(float(AsteroidMapSize))
														[
															SNew(SImage).Image(&AsteroidBrush)
														]
												]
												+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(10.0f)
												[
													SNew(STextBlock)
														.Text(FText::FromString(TEXT("Asteroid map\nSide view along the Y axis\nLines every 30 degrees\n\nWhite: HIVE\nCyan: scanned zone\nYellow line: shown layer\nBright part: visible map window")))
														.ColorAndOpacity(FLinearColor(0.6f, 0.7f, 0.8f, 1.0f))
														.AutoWrapText(true)
												]
										]
								]
						]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 10.0f, 0.0f, 0.0f)
						[
							SNew(SBorder).BorderImage(White).BorderBackgroundColor(PanelColour).Padding(FMargin(10.0f))
								[
									SAssignNew(InfoText, STextBlock).ColorAndOpacity(FLinearColor::White).AutoWrapText(true)
								]
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 10.0f, 0.0f, 0.0f)
						[
							SNew(SBorder).BorderImage(White).BorderBackgroundColor(PanelColour).Padding(FMargin(10.0f))
								[
									Legend
								]
						]
				]
		];

	TSharedRef<SWidget> Root =
		SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor(0.04f, 0.06f, 0.08f, 1.0f)).Padding(FMargin(0.0f))
		[
			SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					Rail
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(FMargin(16.0f))
				[
					SNew(SWidgetSwitcher).WidgetIndex(0)
						+ SWidgetSwitcher::Slot()
						[
							MapPage
						]
				]
		];

	Container = Root;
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

void AOSRMSMapScreen::UpdateInput(APlayerController& PlayerController, float DeltaSeconds)
{
	if (PlayerController.WasInputKeyJustPressed(EKeys::BackSpace))
	{
		Close();
		return;
	}
	if (PlayerController.WasInputKeyJustPressed(EKeys::Q))
	{
		ToggleSideAxis();
	}

	const bool bSide = (ViewMode == EOSRMSMapView::Side);
	const double Bound = double(MapBoundBlocks);
	const double MinPixelsPerMeter = FMath::Max(0.02, double(FMath::Min(GMapWidth, GMapHeight)) / (2.0 * Bound));
	const bool bShift = PlayerController.IsInputKeyDown(EKeys::LeftShift) || PlayerController.IsInputKeyDown(EKeys::RightShift);
	const bool bCtrl = PlayerController.IsInputKeyDown(EKeys::LeftControl) || PlayerController.IsInputKeyDown(EKeys::RightControl);
	const bool bAlt = PlayerController.IsInputKeyDown(EKeys::LeftAlt) || PlayerController.IsInputKeyDown(EKeys::RightAlt);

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
			Px = double(Local.X) * double(GMapWidth) / double(Size.X);
			Py = double(Local.Y) * double(GMapHeight) / double(Size.Y);
			bInside = Px >= 0.0 && Py >= 0.0 && Px < double(GMapWidth) && Py < double(GMapHeight);
		}
	}

	// Home: back to HIVE, default zoom.
	if (PlayerController.WasInputKeyJustPressed(EKeys::Home))
	{
		PixelsPerMeter = 2.0;
		if (bSide)
		{
			SidePlane = (SideAxis == 1) ? HiveBlock.Y : HiveBlock.X;
			SideCenterH = (SideAxis == 1) ? HiveMeters.X : HiveMeters.Y;
			SideCenterZ = double(TopZ) - 100.0;
		}
		else
		{
			CenterX = HiveMeters.X;
			CenterY = HiveMeters.Y;
			DepthBlocks = 0;
		}
		bMapDirty = true;
	}

	// Pan with the right mouse button.
	const bool bRightDown = PlayerController.IsInputKeyDown(EKeys::RightMouseButton);
	if (bRightDown && (bInside || bPanning))
	{
		if (bPanning)
		{
			const double DeltaH = (Px - LastCursorPx) / PixelsPerMeter;
			const double DeltaV = (Py - LastCursorPy) / PixelsPerMeter;
			if (bSide)
			{
				SideCenterH -= DeltaH;
				SideCenterZ += DeltaV;
			}
			else
			{
				CenterY -= DeltaH;
				CenterX += DeltaV;
			}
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

	// Pan with the keys: up and right on the screen.
	{
		const double Speed = (bShift ? 1800.0 : 600.0) / PixelsPerMeter;
		double MoveUp = 0.0;
		double MoveRight = 0.0;
		if (PlayerController.IsInputKeyDown(EKeys::W) || PlayerController.IsInputKeyDown(EKeys::Up)) { MoveUp += 1.0; }
		if (PlayerController.IsInputKeyDown(EKeys::S) || PlayerController.IsInputKeyDown(EKeys::Down)) { MoveUp -= 1.0; }
		if (PlayerController.IsInputKeyDown(EKeys::D) || PlayerController.IsInputKeyDown(EKeys::Right)) { MoveRight += 1.0; }
		if (PlayerController.IsInputKeyDown(EKeys::A) || PlayerController.IsInputKeyDown(EKeys::Left)) { MoveRight -= 1.0; }
		if (MoveUp != 0.0 || MoveRight != 0.0)
		{
			if (bSide)
			{
				SideCenterZ += MoveUp * Speed * double(DeltaSeconds);
				SideCenterH += MoveRight * Speed * double(DeltaSeconds);
			}
			else
			{
				CenterX += MoveUp * Speed * double(DeltaSeconds);
				CenterY += MoveRight * Speed * double(DeltaSeconds);
			}
			bMapDirty = true;
		}
	}

	// Zoom, and depth (top view) or the position of the plane (side view).
	int32 Wheel = 0;
	if (PlayerController.WasInputKeyJustPressed(EKeys::MouseScrollUp)) { ++Wheel; }
	if (PlayerController.WasInputKeyJustPressed(EKeys::MouseScrollDown)) { --Wheel; }
	if (Wheel != 0)
	{
		if (bCtrl)
		{
			PixelsPerMeter = FMath::Clamp(PixelsPerMeter * FMath::Pow(1.25, double(Wheel)), MinPixelsPerMeter, 16.0);
		}
		else
		{
			const int32 Step = bAlt ? 100 : (bShift ? 10 : 1);
			if (bSide)
			{
				SidePlane += Wheel * Step;
			}
			else
			{
				DepthBlocks = FMath::Clamp(DepthBlocks - Wheel * Step, 0, MaxDepthBlocks);
			}
		}
		bMapDirty = true;
	}
	if (PlayerController.WasInputKeyJustPressed(EKeys::PageUp))
	{
		if (bSide) { SidePlane += 100; }
		else { DepthBlocks = FMath::Clamp(DepthBlocks - 100, 0, MaxDepthBlocks); }
		bMapDirty = true;
	}
	if (PlayerController.WasInputKeyJustPressed(EKeys::PageDown))
	{
		if (bSide) { SidePlane -= 100; }
		else { DepthBlocks = FMath::Clamp(DepthBlocks + 100, 0, MaxDepthBlocks); }
		bMapDirty = true;
	}

	PixelsPerMeter = FMath::Clamp(PixelsPerMeter, MinPixelsPerMeter, 16.0);
	if (bSide)
	{
		SidePlane = FMath::Clamp(SidePlane, -MapBoundBlocks, MapBoundBlocks);
		SideCenterH = FMath::Clamp(SideCenterH, -Bound, Bound);
		SideCenterZ = FMath::Clamp(SideCenterZ, -Bound, Bound);
	}
	else
	{
		CenterX = FMath::Clamp(CenterX, -Bound, Bound);
		CenterY = FMath::Clamp(CenterY, -Bound, Bound);
	}

	const bool bHadHover = bHover;
	const FOSRMSBlockCoord OldHover = HoverBlock;
	if (bInside && !bPanning)
	{
		const double HalfWidth = double(GMapWidth) * 0.5;
		const double HalfHeight = double(GMapHeight) * 0.5;
		const double RowCentre = bSide ? SideCenterZ : CenterX;
		const double ColCentre = bSide ? SideCenterH : CenterY;
		const int32 Row = FMath::FloorToInt(RowCentre + (HalfHeight - Py) / PixelsPerMeter);
		const int32 Col = FMath::FloorToInt(ColCentre + (Px - HalfWidth) / PixelsPerMeter);
		HoverBlock = bSide ? MapCellBlock(SideAxis, SidePlane, Row, Col) : MapCellBlock(0, TopZ - DepthBlocks, Row, Col);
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
	++FrameCounter;

	const bool bSide = (ViewMode == EOSRMSMapView::Side);
	CurrentZ = TopZ - DepthBlocks;
	const int32 Axis = bSide ? SideAxis : 0;
	const int32 Plane = bSide ? SidePlane : CurrentZ;
	const double RowCentre = bSide ? SideCenterZ : CenterX;
	const double ColCentre = bSide ? SideCenterH : CenterY;

	CurrentLevel = (PixelsPerMeter >= 1.0)
		? 0
		: FMath::Clamp(FMath::FloorToInt(FMath::Log2(float(1.0 / PixelsPerMeter))), 0, MapMaxLevel);
	const int32 CellSize = 1 << CurrentLevel;

	const double HalfWidth = double(GMapWidth) * 0.5;
	const double HalfHeight = double(GMapHeight) * 0.5;
	const int32 MinRow = FMath::Clamp(FMath::FloorToInt(RowCentre - HalfHeight / PixelsPerMeter), -MapBoundBlocks, MapBoundBlocks);
	const int32 MaxRow = FMath::Clamp(FMath::FloorToInt(RowCentre + HalfHeight / PixelsPerMeter), -MapBoundBlocks, MapBoundBlocks);
	const int32 MinCol = FMath::Clamp(FMath::FloorToInt(ColCentre - HalfWidth / PixelsPerMeter), -MapBoundBlocks, MapBoundBlocks);
	const int32 MaxCol = FMath::Clamp(FMath::FloorToInt(ColCentre + HalfWidth / PixelsPerMeter), -MapBoundBlocks, MapBoundBlocks);
	const int32 MinTx = (MinRow >> CurrentLevel) >> MapTileShift;
	const int32 MaxTx = (MaxRow >> CurrentLevel) >> MapTileShift;
	const int32 MinTy = (MinCol >> CurrentLevel) >> MapTileShift;
	const int32 MaxTy = (MaxCol >> CurrentLevel) >> MapTileShift;

	PendingTiles.Reset();
	for (int32 Tx = MinTx; Tx <= MaxTx; ++Tx)
	{
		for (int32 Ty = MinTy; Ty <= MaxTy; ++Ty)
		{
			FOSRMSMapTileKey Key;
			Key.Axis = Axis;
			Key.Z = Plane;
			Key.Level = CurrentLevel;
			Key.Tx = Tx;
			Key.Ty = Ty;
			FOSRMSMapTile& Tile = Tiles.FindOrAdd(Key);
			Tile.LastUsedFrame = FrameCounter;
			if (Tile.EditVersion != Voxel.GetEditVersion())
			{
				Tile.EditVersion = Voxel.GetEditVersion();
				Tile.RebuildRow = 0;
			}
			if (Tile.RebuildRow < MapTileSize)
			{
				PendingTiles.Add(Key);
			}
		}
	}

	if (Tiles.Num() > MapMaxTiles)
	{
		for (auto It = Tiles.CreateIterator(); It; ++It)
		{
			if (It.Value().LastUsedFrame != FrameCounter)
			{
				It.RemoveCurrent();
			}
		}
	}

	if (PendingTiles.Num() == 0)
	{
		return;
	}

	PendingTiles.Sort([&](const FOSRMSMapTileKey& A, const FOSRMSMapTileKey& B)
		{
			auto Distance2 = [&](const FOSRMSMapTileKey& K)
				{
					const double Rc = (double(K.Tx) + 0.5) * double(MapTileSize) * double(CellSize);
					const double Cc = (double(K.Ty) + 0.5) * double(MapTileSize) * double(CellSize);
					return FMath::Square(Rc - RowCentre) + FMath::Square(Cc - ColCentre);
				};
			return Distance2(A) < Distance2(B);
		});

	const FOSRMSBlockComposition Background;
	int32 BackgroundAmounts[OSRMSVoxelConstants::ResourceCount];
	Background.GetAmounts(BackgroundAmounts);
	const int64 MaxDistance2 = int64(ScanRadiusMeters + 1.0) * int64(ScanRadiusMeters + 1.0);

	const double Start = FPlatformTime::Seconds();
	for (const FOSRMSMapTileKey& Key : PendingTiles)
	{
		FOSRMSMapTile* Tile = Tiles.Find(Key);
		if (!Tile)
		{
			continue;
		}
		if (Tile->State.Num() != MapTileSize * MapTileSize)
		{
			Tile->State.Init(0, MapTileSize * MapTileSize);
			Tile->Colour.Init(ColRockKnown, MapTileSize * MapTileSize);
			Tile->Resource.Init(255, MapTileSize * MapTileSize);
		}
		const int32 KeyCellSize = 1 << Key.Level;
		while (Tile->RebuildRow < MapTileSize)
		{
			if ((FPlatformTime::Seconds() - Start) >= BudgetSeconds)
			{
				return;
			}
			const int32 LocalRow = Tile->RebuildRow;
			const int32 CellRow = Key.Tx * MapTileSize + LocalRow;
			const int32 RowBlock = CellRow * KeyCellSize + (KeyCellSize >> 1);
			for (int32 Col = 0; Col < MapTileSize; ++Col)
			{
				const int32 CellCol = Key.Ty * MapTileSize + Col;
				const int32 ColBlock = CellCol * KeyCellSize + (KeyCellSize >> 1);
				const FOSRMSBlockCoord Block = MapCellBlock(Key.Axis, Key.Z, RowBlock, ColBlock);
				const EOSRMSBlockState State = Voxel.GetBlockState(Block);
				const int32 Index = LocalRow * MapTileSize + Col;
				Tile->State[Index] = static_cast<uint8>(State);
				FColor Colour = ColRockKnown;
				uint8 ResourceId = 255;
				if (State == EOSRMSBlockState::Solid)
				{
					const int64 Dx = int64(Block.X) - HiveBlock.X;
					const int64 Dy = int64(Block.Y) - HiveBlock.Y;
					const int64 Dz = int64(Block.Z) - HiveBlock.Z;
					if (Dx * Dx + Dy * Dy + Dz * Dz <= MaxDistance2)
					{
						Colour = ColourForComposition(Voxel.GetComposition(Block), BackgroundAmounts, &ResourceId);
					}
				}
				Tile->Colour[Index] = Colour;
				Tile->Resource[Index] = ResourceId;
			}
			++Tile->RebuildRow;
			Tile->ValidRows = FMath::Max(Tile->ValidRows, Tile->RebuildRow);
			bMapDirty = true;
		}
	}
}

void AOSRMSMapScreen::RenderCells(int32 Axis, int32 Plane, double RowCentre, double ColCentre)
{
	const FOSRMSKnowledge& Know = OSRMSGetKnowledge();
	const int32 Level = CurrentLevel;
	const int32 CellSize = 1 << Level;
	const double HalfWidth = double(GMapWidth) * 0.5;
	const double HalfHeight = double(GMapHeight) * 0.5;
	const double Inv = 1.0 / PixelsPerMeter;

	FOSRMSChunkCoord LastChunk(MAX_int32, MAX_int32, MAX_int32);
	const TArray<uint32>* Bits = nullptr;
	FOSRMSMapTileKey LastKey;
	bool bHasLastKey = false;
	const FOSRMSMapTile* Tile = nullptr;

	for (int32 Py = 0; Py < GMapHeight; ++Py)
	{
		const int32 RowBlock = FMath::FloorToInt(RowCentre + (HalfHeight - (double(Py) + 0.5)) * Inv);
		const int32 CellRow = RowBlock >> Level;
		const int32 Tx = CellRow >> MapTileShift;
		const int32 LocalRow = CellRow & MapTileMask;
		const int32 RepRow = CellRow * CellSize + (CellSize >> 1);
		for (int32 Px = 0; Px < GMapWidth; ++Px)
		{
			const int32 ColBlock = FMath::FloorToInt(ColCentre + ((double(Px) + 0.5) - HalfWidth) * Inv);
			const int32 CellCol = ColBlock >> Level;
			const int32 Ty = CellCol >> MapTileShift;
			const int32 LocalCol = CellCol & MapTileMask;

			if (!bHasLastKey || Tx != LastKey.Tx || Ty != LastKey.Ty)
			{
				LastKey.Axis = Axis;
				LastKey.Z = Plane;
				LastKey.Level = Level;
				LastKey.Tx = Tx;
				LastKey.Ty = Ty;
				bHasLastKey = true;
				Tile = Tiles.Find(LastKey);
			}

			FColor Colour = ColAir;
			if (!Tile || LocalRow >= Tile->ValidRows)
			{
				const bool bInBounds = FMath::Abs(RowBlock) <= MapBoundBlocks && FMath::Abs(ColBlock) <= MapBoundBlocks;
				Colour = bInBounds ? ColPending : ColAir;
			}
			else
			{
				const int32 Index = LocalRow * MapTileSize + LocalCol;
				const uint8 State = Tile->State[Index];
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
					const FOSRMSBlockCoord Block = MapCellBlock(Axis, Plane, RepRow, CellCol * CellSize + (CellSize >> 1));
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
					if (!bKnown)
					{
						Colour = ColUnknown;
					}
					else if (FilterResource >= 0 && Tile->Resource[Index] != uint8(FilterResource))
					{
						Colour = ColFilteredOut;
					}
					else
					{
						Colour = Tile->Colour[Index];
					}
				}
			}
			Pixels[Py * GMapWidth + Px] = Colour;
		}
	}

	// Surface edge: solid pixels next to space.
	{
		TArray<int32> EdgeIndices;
		for (int32 Y = 1; Y < GMapHeight - 1; ++Y)
		{
			for (int32 X = 1; X < GMapWidth - 1; ++X)
			{
				const int32 I = Y * GMapWidth + X;
				if (Pixels[I] == ColAir)
				{
					continue;
				}
				if (Pixels[I - 1] == ColAir || Pixels[I + 1] == ColAir || Pixels[I - GMapWidth] == ColAir || Pixels[I + GMapWidth] == ColAir)
				{
					EdgeIndices.Add(I);
				}
			}
		}
		for (const int32 I : EdgeIndices)
		{
			Pixels[I] = ColSurface;
		}
	}
}

void AOSRMSMapScreen::RenderSideView()
{
	const FOSRMSKnowledge& Know = OSRMSGetKnowledge();
	const double HalfWidth = double(GMapWidth) * 0.5;
	const double HalfHeight = double(GMapHeight) * 0.5;
	const double Ppm = PixelsPerMeter;

	RenderCells(SideAxis, SidePlane, SideCenterZ, SideCenterH);

	auto ToPx = [&](double MetersH) { return HalfWidth + (MetersH - SideCenterH) * Ppm; };
	auto ToPy = [&](double MetersZ) { return HalfHeight - (MetersZ - SideCenterZ) * Ppm; };

	// The grid is aligned to HIVE: horizontal offsets along the section, vertical offsets in depth below the HIVE surface layer.
	const double OriginH = double(SideAxis == 1 ? HiveBlock.X : HiveBlock.Y);
	const double OriginZ = double(TopZ);
	const double Major = MapGridSpacing(Ppm);
	const double Minor = Major / 5.0;
	const double HMin = SideCenterH - HalfWidth / Ppm;
	const double HMax = SideCenterH + HalfWidth / Ppm;
	const double ZMin = SideCenterZ - HalfHeight / Ppm;
	const double ZMax = SideCenterZ + HalfHeight / Ppm;

	auto GridPass = [&](double Spacing, float Alpha)
		{
			for (double V = OriginH + FMath::CeilToDouble((HMin - OriginH) / Spacing) * Spacing; V <= HMax; V += Spacing)
			{
				const int32 X = FMath::FloorToInt(ToPx(V));
				for (int32 Y = 0; Y < GMapHeight; ++Y) { BlendPixel(Pixels, X, Y, ColGrid, Alpha); }
			}
			for (double V = OriginZ + FMath::CeilToDouble((ZMin - OriginZ) / Spacing) * Spacing; V <= ZMax; V += Spacing)
			{
				const int32 Y = FMath::FloorToInt(ToPy(V));
				for (int32 X = 0; X < GMapWidth; ++X) { BlendPixel(Pixels, X, Y, ColGrid, Alpha); }
			}
		};
	if (Minor * Ppm >= 10.0)
	{
		GridPass(Minor, 0.12f);
	}
	GridPass(Major, 0.30f);

	auto OffsetLabel = [](double Offset, TCHAR Plus, TCHAR Minus) -> FString
		{
			const int32 Value = FMath::RoundToInt(FMath::Abs(Offset));
			if (Value == 0)
			{
				return FString(TEXT("0"));
			}
			const FString Number = (Value >= 1000 && Value % 1000 == 0)
				? FString::Printf(TEXT("%dk"), Value / 1000)
				: FString::Printf(TEXT("%d"), Value);
			return FString::Printf(TEXT("%c %s"), Offset > 0.0 ? Plus : Minus, *Number);
		};
	const TCHAR PlusLetter = (SideAxis == 1) ? TEXT('N') : TEXT('E');
	const TCHAR MinusLetter = (SideAxis == 1) ? TEXT('S') : TEXT('W');
	for (double V = OriginH + FMath::CeilToDouble((HMin - OriginH) / Major) * Major; V <= HMax; V += Major)
	{
		DrawMapText(Pixels, FMath::FloorToInt(ToPx(V)) + 3, 3, OffsetLabel(V - OriginH, PlusLetter, MinusLetter), ColLabel, 2);
	}
	for (double V = OriginZ + FMath::CeilToDouble((ZMin - OriginZ) / Major) * Major; V <= ZMax; V += Major)
	{
		DrawMapText(Pixels, 3, FMath::FloorToInt(ToPy(V)) + 3, OffsetLabel(OriginZ - V, TEXT('D'), TEXT('U')), ColLabel, 2);
	}

	// The layer of the top view.
	{
		const int32 LineY = FMath::RoundToInt(ToPy(double(TopZ - DepthBlocks) + 0.5));
		for (int32 X = 0; X < GMapWidth; ++X)
		{
			if (((X / 8) % 2) == 0)
			{
				BlendPixel(Pixels, X, LineY, ColHover, 0.7f);
			}
		}
	}

	// Scan range: the cross-section of the scanned sphere with this plane.
	{
		const double HiveH = (SideAxis == 1) ? HiveMeters.X : HiveMeters.Y;
		const double PlaneOffset = ((SideAxis == 1) ? HiveMeters.Y : HiveMeters.X) - (double(SidePlane) + 0.5);
		const double SphereRadius = bPulsing ? PulseRadius : (Know.GetKnownCount() > 0 ? ScanRadiusMeters : 0.0);
		const double RingMeters = FMath::Sqrt(FMath::Max(0.0, SphereRadius * SphereRadius - PlaneOffset * PlaneOffset));
		if (RingMeters > 0.5)
		{
			const double RingPx = RingMeters * Ppm;
			const double Cx = ToPx(HiveH);
			const double Cy = ToPy(HiveMeters.Z);
			const int32 Steps = FMath::Clamp(int32(RingPx * 6.5), 64, 4000);
			for (int32 i = 0; i < Steps; ++i)
			{
				if (!bPulsing && ((i / 40) % 2) == 1)
				{
					continue;
				}
				const double Angle = 2.0 * UE_DOUBLE_PI * double(i) / double(Steps);
				const int32 X = FMath::RoundToInt(Cx + FMath::Cos(Angle) * RingPx);
				const int32 Y = FMath::RoundToInt(Cy + FMath::Sin(Angle) * RingPx);
				FillRect(Pixels, X, Y, X + 1, Y + 1, ColRing, 0.9f);
			}
		}
	}

	// HIVE: bright when it lies on the plane, dim when it lies beside it.
	{
		const double HiveH = (SideAxis == 1) ? HiveMeters.X : HiveMeters.Y;
		// Horizontal extent along the view: length along X, or the asymmetric width along Y.
		const double MinExtent = (SideAxis == 1) ? AOSRMSStartZone::HiveHalfLengthMeters : AOSRMSStartZone::HiveLeftExtentMeters;
		const double MaxExtent = (SideAxis == 1) ? AOSRMSStartZone::HiveHalfLengthMeters : AOSRMSStartZone::HiveRightExtentMeters;
		const double PlaneOffset = ((SideAxis == 1) ? HiveMeters.Y : HiveMeters.X) - (double(SidePlane) + 0.5);
		// Distance from the HIVE centre to the shown plane, with 0.5 m tolerance.
		const double PlaneFromHive = -PlaneOffset;
		const bool bOnPlane = (SideAxis == 1)
			? (PlaneFromHive >= -(AOSRMSStartZone::HiveLeftExtentMeters + 0.5) && PlaneFromHive <= AOSRMSStartZone::HiveRightExtentMeters + 0.5)
			: FMath::Abs(PlaneFromHive) <= AOSRMSStartZone::HiveHalfLengthMeters + 0.5;
		int32 X0 = FMath::FloorToInt(ToPx(HiveH - MinExtent));
		int32 X1 = FMath::CeilToInt(ToPx(HiveH + MaxExtent));
		const int32 Y0 = FMath::FloorToInt(ToPy(HiveMeters.Z + 1.5));
		const int32 Y1 = FMath::CeilToInt(ToPy(HiveMeters.Z - 1.5));
		if (X1 - X0 < 3)
		{
			X0 -= 1;
			X1 += 1;
		}
		FillRect(Pixels, X0, Y0, X1, Y1, ColHive, bOnPlane ? 0.9f : 0.35f);
		if (bOnPlane)
		{
			OutlineRect(Pixels, X0, Y0, X1, Y1, FColor::White);
		}
	}

	if (bHover)
	{
		const double HoverH = (SideAxis == 1) ? double(HoverBlock.X) : double(HoverBlock.Y);
		OutlineRect(Pixels,
			FMath::FloorToInt(ToPx(HoverH)), FMath::FloorToInt(ToPy(double(HoverBlock.Z + 1))),
			FMath::FloorToInt(ToPx(HoverH + 1.0)), FMath::FloorToInt(ToPy(double(HoverBlock.Z))), ColHover);
	}

	if (SideAxis == 1)
	{
		DrawSideCompass(Pixels, TEXT('S'), TEXT('N'));
	}
	else
	{
		DrawSideCompass(Pixels, TEXT('W'), TEXT('E'));
	}
	DrawScaleBar(Pixels, Ppm);
	UploadMapPixels();
}

void AOSRMSMapScreen::UploadMapPixels()
{
	if (MapTexture && MapTexture->GetPlatformData() && MapTexture->GetPlatformData()->Mips.Num() > 0)
	{
		FTexture2DMipMap& Mip = MapTexture->GetPlatformData()->Mips[0];
		void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Data, Pixels.GetData(), Pixels.Num() * sizeof(FColor));
		Mip.BulkData.Unlock();
		MapTexture->UpdateResource();
	}
}

void AOSRMSMapScreen::RenderMap()
{
	if (ViewMode == EOSRMSMapView::Side)
	{
		RenderSideView();
		return;
	}

	const FOSRMSKnowledge& Know = OSRMSGetKnowledge();
	const int32 Z = CurrentZ;
	const double HalfWidth = double(GMapWidth) * 0.5;
	const double HalfHeight = double(GMapHeight) * 0.5;
	const double Ppm = PixelsPerMeter;

	RenderCells(0, Z, CenterX, CenterY);


	auto ToPx = [&](double MetersY) { return HalfWidth + (MetersY - CenterY) * Ppm; };
	auto ToPy = [&](double MetersX) { return HalfHeight - (MetersX - CenterX) * Ppm; };

	// The grid is aligned to the block of HIVE, so the labels are whole metres from HIVE.
	const double OriginX = double(HiveBlock.X);
	const double OriginY = double(HiveBlock.Y);
	const double Major = MapGridSpacing(Ppm);
	const double Minor = Major / 5.0;

	auto GridPass = [&](double Spacing, float Alpha)
		{
			const double YMin = CenterY - HalfWidth / Ppm;
			const double YMax = CenterY + HalfWidth / Ppm;
			for (double V = OriginY + FMath::CeilToDouble((YMin - OriginY) / Spacing) * Spacing; V <= YMax; V += Spacing)
			{
				const int32 X = FMath::FloorToInt(ToPx(V));
				for (int32 Y = 0; Y < GMapHeight; ++Y) { BlendPixel(Pixels, X, Y, ColGrid, Alpha); }
			}
			const double XMin = CenterX - HalfHeight / Ppm;
			const double XMax = CenterX + HalfHeight / Ppm;
			for (double V = OriginX + FMath::CeilToDouble((XMin - OriginX) / Spacing) * Spacing; V <= XMax; V += Spacing)
			{
				const int32 Y = FMath::FloorToInt(ToPy(V));
				for (int32 X = 0; X < GMapWidth; ++X) { BlendPixel(Pixels, X, Y, ColGrid, Alpha); }
			}
		};
	if (Minor * Ppm >= 10.0)
	{
		GridPass(Minor, 0.12f);
	}
	GridPass(Major, 0.30f);

	auto OffsetLabel = [](double Offset, TCHAR Plus, TCHAR Minus) -> FString
		{
			const int32 Value = FMath::RoundToInt(FMath::Abs(Offset));
			if (Value == 0)
			{
				return FString(TEXT("0"));
			}
			const FString Number = (Value >= 1000 && Value % 1000 == 0)
				? FString::Printf(TEXT("%dk"), Value / 1000)
				: FString::Printf(TEXT("%d"), Value);
			return FString::Printf(TEXT("%c %s"), Offset > 0.0 ? Plus : Minus, *Number);
		};
	{
		const double YMin = CenterY - HalfWidth / Ppm;
		const double YMax = CenterY + HalfWidth / Ppm;
		for (double V = OriginY + FMath::CeilToDouble((YMin - OriginY) / Major) * Major; V <= YMax; V += Major)
		{
			DrawMapText(Pixels, FMath::FloorToInt(ToPx(V)) + 3, 3, OffsetLabel(V - OriginY, TEXT('E'), TEXT('W')), ColLabel, 2);
		}
		const double XMin = CenterX - HalfHeight / Ppm;
		const double XMax = CenterX + HalfHeight / Ppm;
		for (double V = OriginX + FMath::CeilToDouble((XMin - OriginX) / Major) * Major; V <= XMax; V += Major)
		{
			DrawMapText(Pixels, 3, FMath::FloorToInt(ToPy(V)) + 3, OffsetLabel(V - OriginX, TEXT('N'), TEXT('S')), ColLabel, 2);
		}
	}

	// HIVE footprint (length along X, width along Y; wider on the printer side).
	{
		const int32 X0 = FMath::FloorToInt(ToPx(HiveMeters.Y - AOSRMSStartZone::HiveLeftExtentMeters));
		const int32 X1 = FMath::CeilToInt(ToPx(HiveMeters.Y + AOSRMSStartZone::HiveRightExtentMeters));
		const int32 Y0 = FMath::FloorToInt(ToPy(HiveMeters.X + AOSRMSStartZone::HiveHalfLengthMeters));
		const int32 Y1 = FMath::CeilToInt(ToPy(HiveMeters.X - AOSRMSStartZone::HiveHalfLengthMeters));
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
	// Scan range: the cross-section of the scanned sphere at this layer. Solid while pulsing, dotted when done.
	{
		const double RingSphereRadius = bPulsing ? PulseRadius : (Know.GetKnownCount() > 0 ? ScanRadiusMeters : 0.0);
		const double Dz = (double(Z) + 0.5) - HiveMeters.Z;
		const double RingMeters = FMath::Sqrt(FMath::Max(0.0, RingSphereRadius * RingSphereRadius - Dz * Dz));
		if (RingMeters > 0.5)
		{
			const double RingPx = RingMeters * Ppm;
			const double Cx = ToPx(HiveMeters.Y);
			const double Cy = ToPy(HiveMeters.X);
			const int32 Steps = FMath::Clamp(int32(RingPx * 6.5), 64, 4000);
			for (int32 i = 0; i < Steps; ++i)
			{
				if (!bPulsing && ((i / 40) % 2) == 1)
				{
					continue;
				}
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

	// Section line of the side view: it runs through the centre of the map.
	{
		const bool bAlongY = (SideAxis == 1);
		const int32 Mid = bAlongY ? FMath::RoundToInt(HalfWidth) : FMath::RoundToInt(HalfHeight);
		const int32 Length = bAlongY ? GMapHeight : GMapWidth;
		for (int32 I = 0; I < Length; ++I)
		{
			if (((I / 8) % 2) == 0)
			{
				BlendPixel(Pixels, bAlongY ? Mid : I, bAlongY ? I : Mid, ColHover, 0.6f);
			}
		}
		DrawMapText(Pixels, bAlongY ? Mid + 4 : 20, bAlongY ? 20 : Mid + 4, bAlongY ? TEXT("N-S") : TEXT("E-W"), ColHover, 2);
	}

	DrawCompass(Pixels);
	DrawScaleBar(Pixels, Ppm);

	UploadMapPixels();
}

void AOSRMSMapScreen::BuildAsteroidBase()
{
	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	const double Half = double(AsteroidMapSize) * 0.5;

	AsteroidOutlineRadius.SetNumUninitialized(AsteroidOutlineSamples);
	for (int32 i = 0; i < AsteroidOutlineSamples; ++i)
	{
		const double Angle = 2.0 * UE_DOUBLE_PI * double(i) / double(AsteroidOutlineSamples);
		AsteroidOutlineRadius[i] = Voxel.GetSurfaceRadius(FVector(FMath::Sin(Angle), 0.0, FMath::Cos(Angle)));
	}
	AsteroidPixelsPerMeter = (Half - 4.0) / FMath::Max(Voxel.GetMaxSurfaceRadius(), 1.0);

	AsteroidBase.SetNumUninitialized(AsteroidMapSize * AsteroidMapSize);
	for (int32 Py = 0; Py < AsteroidMapSize; ++Py)
	{
		for (int32 Px = 0; Px < AsteroidMapSize; ++Px)
		{
			const double Mx = ((double(Px) + 0.5) - Half) / AsteroidPixelsPerMeter;
			const double Mz = (Half - (double(Py) + 0.5)) / AsteroidPixelsPerMeter;
			const double Dist = FMath::Sqrt(Mx * Mx + Mz * Mz);
			double Angle = FMath::Atan2(Mx, Mz);
			if (Angle < 0.0)
			{
				Angle += 2.0 * UE_DOUBLE_PI;
			}
			const int32 Index = FMath::RoundToInt(Angle / (2.0 * UE_DOUBLE_PI) * double(AsteroidOutlineSamples)) % AsteroidOutlineSamples;
			const double Radius = AsteroidOutlineRadius[Index];

			FColor Colour = ColAsteroidBackground;
			if (Dist <= Radius)
			{
				Colour = (Radius - Dist <= 1.5 / AsteroidPixelsPerMeter) ? ColAsteroidEdge : ColAsteroidBody;
			}
			AsteroidBase[Py * AsteroidMapSize + Px] = Colour;
		}
	}
}

void AOSRMSMapScreen::RenderAsteroidMap()
{
	if (AsteroidBase.Num() != AsteroidMapSize * AsteroidMapSize)
	{
		return;
	}
	AsteroidPixels = AsteroidBase;

	const double Half = double(AsteroidMapSize) * 0.5;
	const double Scale = AsteroidPixelsPerMeter;
	auto ToPx = [&](double MetersX) { return Half + MetersX * Scale; };
	auto ToPy = [&](double MetersZ) { return Half - MetersZ * Scale; };

	// Latitude and longitude lines every 30 degrees. Only the front half (Y >= 0) is drawn.
	const double GridRadius = OSRMSGetDebugVoxelWorld().GetBaseRadius();
	constexpr int32 GridStepDegrees = 30;
	for (int32 Lat = -60; Lat <= 60; Lat += GridStepDegrees)
	{
		const double Phi = FMath::DegreesToRadians(double(Lat));
		const double Z = GridRadius * FMath::Sin(Phi);
		const double HalfWidth = GridRadius * FMath::Cos(Phi);
		DrawAsteroidLine(AsteroidPixels, ToPx(-HalfWidth), ToPy(Z), ToPx(HalfWidth), ToPy(Z), ColAsteroidGrid, 0.45f);
	}
	for (int32 Lon = 0; Lon <= 180; Lon += GridStepDegrees)
	{
		const double Lambda = FMath::DegreesToRadians(double(Lon));
		bool bHasPrevious = false;
		double PreviousPx = 0.0;
		double PreviousPy = 0.0;
		for (int32 Lat = -90; Lat <= 90; Lat += 5)
		{
			const double Phi = FMath::DegreesToRadians(double(Lat));
			const double Px = ToPx(GridRadius * FMath::Cos(Lambda) * FMath::Cos(Phi));
			const double Py = ToPy(GridRadius * FMath::Sin(Phi));
			if (bHasPrevious)
			{
				DrawAsteroidLine(AsteroidPixels, PreviousPx, PreviousPy, Px, Py, ColAsteroidGrid, 0.45f);
			}
			bHasPrevious = true;
			PreviousPx = Px;
			PreviousPy = Py;
		}
	}

	// Scanned zone: a disc that grows with the scan pulse.
	const FOSRMSKnowledge& Know = OSRMSGetKnowledge();
	const double ScannedRadius = bPulsing ? PulseRadius : (Know.GetKnownCount() > 0 ? ScanRadiusMeters : 0.0);
	if (ScannedRadius > 0.0)
	{
		const double Cx = ToPx(HiveMeters.X);
		const double Cy = ToPy(HiveMeters.Z);
		const double R = FMath::Max(ScannedRadius * Scale, 2.0);
		for (int32 Y = FMath::FloorToInt(Cy - R); Y <= FMath::CeilToInt(Cy + R); ++Y)
		{
			for (int32 X = FMath::FloorToInt(Cx - R); X <= FMath::CeilToInt(Cx + R); ++X)
			{
				const double Dx = (double(X) + 0.5) - Cx;
				const double Dy = (double(Y) + 0.5) - Cy;
				const double D2 = Dx * Dx + Dy * Dy;
				if (D2 <= R * R)
				{
					const bool bEdge = D2 > (R - 1.0) * (R - 1.0);
					BlendAsteroidPixel(AsteroidPixels, X, Y, ColRing, bEdge ? 1.0f : 0.45f);
				}
			}
		}
	}

	// Shown layer: thin line over the full width, brighter over the part the map window covers.
	const int32 LineY = FMath::RoundToInt(ToPy(double(TopZ - DepthBlocks) + 0.5));
	for (int32 X = 0; X < AsteroidMapSize; ++X)
	{
		BlendAsteroidPixel(AsteroidPixels, X, LineY, ColHover, 0.35f);
	}
	const double ViewHalfMeters = (double(GMapWidth) * 0.5) / PixelsPerMeter;
	const int32 ViewX0 = FMath::FloorToInt(ToPx(CenterX - ViewHalfMeters));
	const int32 ViewX1 = FMath::CeilToInt(ToPx(CenterX + ViewHalfMeters));
	for (int32 X = ViewX0; X <= ViewX1; ++X)
	{
		for (int32 Y = LineY - 1; Y <= LineY + 1; ++Y)
		{
			BlendAsteroidPixel(AsteroidPixels, X, Y, ColHover, 1.0f);
		}
	}

	// HIVE marker (3 x 3 pixels), dimmed when HIVE lies on the back half of the sphere.
	const float HiveAlpha = (HiveMeters.Y >= 0.0) ? 1.0f : 0.5f;
	const int32 HiveX = FMath::RoundToInt(ToPx(HiveMeters.X));
	const int32 HiveY = FMath::RoundToInt(ToPy(HiveMeters.Z));
	for (int32 Y = HiveY - 1; Y <= HiveY + 1; ++Y)
	{
		for (int32 X = HiveX - 1; X <= HiveX + 1; ++X)
		{
			BlendAsteroidPixel(AsteroidPixels, X, Y, FColor::White, HiveAlpha);
		}
	}

	if (AsteroidTexture && AsteroidTexture->GetPlatformData() && AsteroidTexture->GetPlatformData()->Mips.Num() > 0)
	{
		FTexture2DMipMap& Mip = AsteroidTexture->GetPlatformData()->Mips[0];
		void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Data, AsteroidPixels.GetData(), AsteroidPixels.Num() * sizeof(FColor));
		Mip.BulkData.Unlock();
		AsteroidTexture->UpdateResource();
	}
}
	bool AOSRMSMapScreen::ResizeMap(int32 NewWidth, int32 NewHeight)
{
	NewWidth = FMath::Clamp(NewWidth, 64, MapScreenMaxWidth);
	NewHeight = FMath::Clamp(NewHeight, 64, MapScreenMaxHeight);
	if (MapTexture && NewWidth == GMapWidth && NewHeight == GMapHeight)
	{
		return true;
	}

	UTexture2D* NewTexture = UTexture2D::CreateTransient(NewWidth, NewHeight, PF_B8G8R8A8);
	if (!NewTexture)
	{
		return false;
	}
	NewTexture->Filter = TF_Nearest;
	NewTexture->NeverStream = true;
	NewTexture->UpdateResource();

	GMapWidth = NewWidth;
	GMapHeight = NewHeight;
	MapTexture = NewTexture;
	Pixels.SetNumUninitialized(GMapWidth * GMapHeight);
	MapBrush.SetResourceObject(MapTexture);
	MapBrush.DrawAs = ESlateBrushDrawType::Image;
	bMapDirty = true;
	return true;
}

	void AOSRMSMapScreen::UpdateMapSize()
{
	if (!MapImage.IsValid())
	{
		return;
	}
	const auto Size = MapImage->GetCachedGeometry().GetLocalSize();
	if (Size.X < 64.0 || Size.Y < 64.0)
	{
		return;
	}
	const int32 TargetWidth = FMath::Clamp(FMath::RoundToInt(float(Size.X)), 64, MapScreenMaxWidth);
	const int32 TargetHeight = FMath::Clamp(FMath::RoundToInt(float(Size.Y)), 64, MapScreenMaxHeight);
	if (TargetWidth != GMapWidth || TargetHeight != GMapHeight)
	{
		ResizeMap(TargetWidth, TargetHeight);
	}
}

void AOSRMSMapScreen::UpdateInfoText()
{
	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	const FOSRMSKnowledge& Know = OSRMSGetKnowledge();

	const double Latitude = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(HiveMeters.Z / FMath::Max(HiveMeters.Size(), 1.0), -1.0, 1.0)));
	const double Longitude = FMath::RadiansToDegrees(FMath::Atan2(HiveMeters.Y, HiveMeters.X));
	const double Spacing = MapGridSpacing(PixelsPerMeter);

	FString Text;
	if (ViewMode == EOSRMSMapView::Side)
	{
		Text += FString::Printf(TEXT("Side view: %s section at %s = %d (Q switches, wheel moves the plane)\n"),
			SideAxis == 1 ? TEXT("north-south") : TEXT("east-west"), SideAxis == 1 ? TEXT("Y") : TEXT("X"), SidePlane);
		Text += FString::Printf(TEXT("Yellow dashes: top-view layer at %d m depth\n"), DepthBlocks);
	}
	Text += FString::Printf(TEXT("Depth: %d of %d m below the HIVE surface | layer Z %d (centre = 0)\n"), DepthBlocks, MaxDepthBlocks, CurrentZ);
	Text += FString::Printf(TEXT("Zoom: %.2f px/m | grid %.0f m\n"), PixelsPerMeter, Spacing);
	Text += FString::Printf(TEXT("View centre: X %.0f, Y %.0f from the centre | %.0f m N, %.0f m E of HIVE\n"),
		CenterX, CenterY, CenterX - HiveMeters.X, CenterY - HiveMeters.Y);
	Text += TEXT("Grid labels: metres N/E/S/W of HIVE\n");
	if (FilterResource >= 0)
	{
		Text += FString::Printf(TEXT("Filter: %s (click again to clear)\n"), OSRMSGetResourceName(FilterResource));
	}
	Text += FString::Printf(TEXT("HIVE: latitude %.1f, longitude %.1f\n"), Latitude, Longitude);
	Text += FString::Printf(TEXT("Scan: %s | radius %.0f m | known blocks %lld\n"),
		bPulsing ? TEXT("running") : (Know.GetKnownCount() > 0 ? TEXT("done") : TEXT("not done yet")), ScanRadiusMeters, Know.GetKnownCount());
	if (PendingTiles.Num() > 0)
	{
		Text += FString::Printf(TEXT("Map layer is being built (%d tiles left)...\n"), PendingTiles.Num());
	}

	Text += TEXT("\n");
	if (bHover)
	{
		Text += FString::Printf(TEXT("Cursor block (%d, %d, %d)\n"), HoverBlock.X, HoverBlock.Y, HoverBlock.Z);
		Text += FString::Printf(TEXT("%.0f m N, %.0f m E of HIVE\n"), double(HoverBlock.X) - HiveMeters.X, double(HoverBlock.Y) - HiveMeters.Y);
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

	UpdateInput(*PlayerController, DeltaSeconds);
	if (!bOpen)
	{
		return;
	}
	UpdatePulse(DeltaSeconds);
	UpdateMapSize();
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
		RenderAsteroidMap();
	}
	UpdateInfoText();
}