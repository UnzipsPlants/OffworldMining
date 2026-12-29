#include "OSRMSVoxelWorld.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/ArrayWriter.h"
#include "Serialization/MemoryReader.h"
#include "Math/RandomStream.h"

DEFINE_LOG_CATEGORY(LogOSRMSVoxel);

namespace
{
	FORCEINLINE uint32 LocalIndex(const FOSRMSBlockCoord& C)
	{
		using namespace OSRMSVoxelConstants;
		return uint32(C.X & ChunkMask)
			| (uint32(C.Y & ChunkMask) << ChunkShift)
			| (uint32(C.Z & ChunkMask) << (2 * ChunkShift));
	}

	// Temporary vein values (calculation scenario 4.2, not a world generation decision).
	// Vein count: every cell offers VeinsPerCell candidate veins. Bigger cells and fewer candidates give fewer veins.
	// CellShift is a power of two exponent: 6 = 64 m cells, 7 = 128 m cells.
	constexpr int32 CellShift = 7;
	constexpr double CellSizeMeters = double(1 << CellShift);
	constexpr int32 VeinsPerCell = 36;

	// Chance that a candidate vein does not exist.
	constexpr double ChanceNoVein = 0.30;

	// Cumulative shares of the vein types among the veins that exist.
	// Iron 30%, carbon 20%, copper 20%, hydrated 12%, nickel 8%, titanium 6%, uranium 4%.
	constexpr double TypeIronEnd = 0.30;
	constexpr double TypeCarbonEnd = 0.50;
	constexpr double TypeCopperEnd = 0.70;
	constexpr double TypeHydratedEnd = 0.82;
	constexpr double TypeNickelEnd = 0.90;
	constexpr double TypeTitaniumEnd = 0.96;

	// Scar veins: slightly bent, elongated ellipsoids. All values are half sizes in meters.
	// Each value = base + range * random value between 0 and 1.
	constexpr double VeinHalfLengthBase = 14.0;
	constexpr double VeinHalfLengthRange = 90.0;
	constexpr double VeinHalfWidthBase = 3.0;
	constexpr double VeinHalfWidthRange = 2.0;
	constexpr double VeinHalfThicknessBase = 1.5;
	constexpr double VeinHalfThicknessRange = 1.0;
	// Largest bend of the centre line at both tips, as a fraction of the half length.
	constexpr double VeinBendFraction = 0.12;

	// Orientation: this share of the scar veins runs roughly along the surface (perpendicular to the radius),
	// tilted by at most VeinTangentTiltDegrees. The rest has a fully random direction.
	constexpr double ChanceTangentialVein = 0.70;
	constexpr double VeinTangentTiltDegrees = 25.0;

	// Chance that a (non-uranium) vein is a small round vein instead of a scar.
	constexpr double ChanceRoundVein = 0.10;
	constexpr double RoundVeinRadiusBase = 3.0;
	constexpr double RoundVeinRadiusRange = 4.0;

	// Uranium veins always stay small and round.
	constexpr double UraniumRadiusBase = 2.0;
	constexpr double UraniumRadiusRange = 1.0;

	// Largest distance from a vein centre to any point of that vein. Used to find all cells that can matter.
	constexpr double VeinMaxHalfLength = VeinHalfLengthBase + VeinHalfLengthRange;
	constexpr double VeinMaxBend = VeinMaxHalfLength * VeinBendFraction;
	constexpr double VeinMaxHalfCross =
		((VeinHalfWidthBase + VeinHalfWidthRange) > (VeinHalfThicknessBase + VeinHalfThicknessRange))
		? (VeinHalfWidthBase + VeinHalfWidthRange)
		: (VeinHalfThicknessBase + VeinHalfThicknessRange);
	constexpr double VeinMaxReach = VeinMaxHalfLength + VeinMaxBend + VeinMaxHalfCross;

	// Veins are cached per region of 2^VeinRegionShift meters, so composition lookups stay cheap.
	constexpr int32 VeinRegionShift = 6;
	constexpr double VeinRegionSize = double(1 << VeinRegionShift);
	constexpr int32 VeinCacheSize = 64;

	enum class EVeinType : uint8 { None, Iron, Carbon, Copper, Hydrated, Nickel, Titanium, Uranium };

	struct FVein
	{
		EVeinType Type = EVeinType::None;
		FVector Centre = FVector::ZeroVector;
		FVector Axis = FVector(1.0, 0.0, 0.0);
		FVector Side = FVector(0.0, 1.0, 0.0);
		FVector Normal = FVector(0.0, 0.0, 1.0);
		FVector BendDir = FVector(0.0, 1.0, 0.0);
		double Bend = 0.0;
		double HalfLength = 1.0;
		double HalfWidth = 1.0;
		double HalfThickness = 1.0;
		// Squared distance from the centre beyond which no point of this vein can lie.
		double BoundSq = 0.0;
	};

	FORCEINLINE uint32 HashU32(uint32 H)
	{
		H ^= H >> 16;
		H *= 0x7feb352dU;
		H ^= H >> 15;
		H *= 0x846ca68bU;
		H ^= H >> 16;
		return H;
	}

	uint32 HashCell(int32 Cx, int32 Cy, int32 Cz, int32 Seed, uint32 Salt)
	{
		uint32 H = uint32(Seed) * 0x9E3779B1U + Salt * 0x85EBCA6BU;
		H = HashU32(H ^ (uint32(Cx) * 0x27D4EB2FU));
		H = HashU32(H ^ (uint32(Cy) * 0x165667B1U));
		H = HashU32(H ^ (uint32(Cz) * 0xC2B2AE35U));
		return H;
	}

	FORCEINLINE double Unit(uint32 H)
	{
		return double(H) / 4294967296.0;
	}

	void MakeSphere(FVein& Out, double Radius)
	{
		Out.HalfLength = Radius;
		Out.HalfWidth = Radius;
		Out.HalfThickness = Radius;
		Out.Bend = 0.0;
		Out.BoundSq = Radius * Radius;
	}

	// Creates one candidate vein of a cell. Returns false when the candidate does not exist.
	bool MakeVein(int32 Seed, int32 Cx, int32 Cy, int32 Cz, int32 Slot, FVein& Out)
	{
		// One hash per candidate; every other random value is derived from it.
		const uint32 H0 = HashCell(Cx, Cy, Cz, Seed, 100u + uint32(Slot));
		const double Roll = Unit(H0);
		if (Roll < ChanceNoVein)
		{
			return false;
		}
		auto Rand = [H0](uint32 K) { return Unit(HashU32(H0 + K * 0x9E3779B9U)); };

		const double TypeRoll = (Roll - ChanceNoVein) / (1.0 - ChanceNoVein);
		if (TypeRoll < TypeIronEnd) { Out.Type = EVeinType::Iron; }
		else if (TypeRoll < TypeCarbonEnd) { Out.Type = EVeinType::Carbon; }
		else if (TypeRoll < TypeCopperEnd) { Out.Type = EVeinType::Copper; }
		else if (TypeRoll < TypeHydratedEnd) { Out.Type = EVeinType::Hydrated; }
		else if (TypeRoll < TypeNickelEnd) { Out.Type = EVeinType::Nickel; }
		else if (TypeRoll < TypeTitaniumEnd) { Out.Type = EVeinType::Titanium; }
		else { Out.Type = EVeinType::Uranium; }

		Out.Centre = FVector(
			(double(Cx) + Rand(1)) * CellSizeMeters,
			(double(Cy) + Rand(2)) * CellSizeMeters,
			(double(Cz) + Rand(3)) * CellSizeMeters);

		if (Out.Type == EVeinType::Uranium)
		{
			MakeSphere(Out, UraniumRadiusBase + UraniumRadiusRange * Rand(4));
			return true;
		}

		if (Rand(5) < ChanceRoundVein)
		{
			MakeSphere(Out, RoundVeinRadiusBase + RoundVeinRadiusRange * Rand(6));
			return true;
		}

		Out.HalfLength = VeinHalfLengthBase + VeinHalfLengthRange * Rand(7);
		Out.HalfWidth = VeinHalfWidthBase + VeinHalfWidthRange * Rand(8);
		Out.HalfThickness = VeinHalfThicknessBase + VeinHalfThicknessRange * Rand(9);

		// Direction of the long axis. Most veins run roughly along the surface, so they show up as long scars there.
		const FVector Radial = Out.Centre.GetSafeNormal();
		const bool bTangential = !Radial.IsNearlyZero() && Rand(16) < ChanceTangentialVein;
		if (bTangential)
		{
			const FVector UpHelper = (FMath::Abs(Radial.Z) < 0.9) ? FVector(0.0, 0.0, 1.0) : FVector(1.0, 0.0, 0.0);
			const FVector E1 = FVector::CrossProduct(UpHelper, Radial).GetSafeNormal();
			const FVector E2 = FVector::CrossProduct(Radial, E1);
			const double InPlane = Rand(11) * 2.0 * UE_DOUBLE_PI;
			const FVector Tangent = E1 * FMath::Cos(InPlane) + E2 * FMath::Sin(InPlane);
			const double Tilt = (Rand(15) * 2.0 - 1.0) * FMath::DegreesToRadians(VeinTangentTiltDegrees);
			Out.Axis = (Tangent * FMath::Cos(Tilt) + Radial * FMath::Sin(Tilt)).GetSafeNormal();
		}
		else
		{
			const double Z = Rand(10) * 2.0 - 1.0;
			const double Phi = Rand(11) * 2.0 * UE_DOUBLE_PI;
			const double Rxy = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
			Out.Axis = FVector(Rxy * FMath::Cos(Phi), Rxy * FMath::Sin(Phi), Z);
		}

		// Two directions perpendicular to the axis, rotated by a random angle around it.
		const FVector Helper = (FMath::Abs(Out.Axis.Z) < 0.9) ? FVector(0.0, 0.0, 1.0) : FVector(1.0, 0.0, 0.0);
		const FVector SideBase = FVector::CrossProduct(Helper, Out.Axis).GetSafeNormal();
		const FVector NormalBase = FVector::CrossProduct(Out.Axis, SideBase);
		const double Psi = Rand(12) * 2.0 * UE_DOUBLE_PI;
		Out.Side = SideBase * FMath::Cos(Psi) + NormalBase * FMath::Sin(Psi);
		Out.Normal = FVector::CrossProduct(Out.Axis, Out.Side);

		// Slight bend: the centre line curves sideways towards both tips.
		const double Beta = Rand(13) * 2.0 * UE_DOUBLE_PI;
		Out.BendDir = Out.Side * FMath::Cos(Beta) + Out.Normal * FMath::Sin(Beta);
		Out.Bend = Out.HalfLength * VeinBendFraction * Rand(14);

		const double Cross = FMath::Max(Out.HalfWidth, Out.HalfThickness);
		Out.BoundSq = Out.HalfLength * Out.HalfLength + (Out.Bend + Cross) * (Out.Bend + Cross);
		return true;
	}

	// Normalised distance to the vein: 0 at the centre line, 1 at the edge, larger outside.
	double VeinDistance(const FVein& Vein, const FVector& P)
	{
		const FVector D = P - Vein.Centre;
		const double U = FVector::DotProduct(D, Vein.Axis) / Vein.HalfLength;
		if (FMath::Abs(U) > 1.0)
		{
			return 2.0;
		}
		const FVector Relative = D - Vein.BendDir * (Vein.Bend * U * U);
		const double W = FVector::DotProduct(Relative, Vein.Side) / Vein.HalfWidth;
		const double T = FVector::DotProduct(Relative, Vein.Normal) / Vein.HalfThickness;
		return FMath::Sqrt(U * U + W * W + T * T);
	}

	double DistSqToBox(const FVector& P, const FVector& BoxMin, const FVector& BoxMax)
	{
		const double Dx = FMath::Max3(BoxMin.X - P.X, 0.0, P.X - BoxMax.X);
		const double Dy = FMath::Max3(BoxMin.Y - P.Y, 0.0, P.Y - BoxMax.Y);
		const double Dz = FMath::Max3(BoxMin.Z - P.Z, 0.0, P.Z - BoxMax.Z);
		return Dx * Dx + Dy * Dy + Dz * Dz;
	}

	struct FVeinCacheEntry
	{
		bool bValid = false;
		int32 Seed = 0;
		int32 Qx = 0;
		int32 Qy = 0;
		int32 Qz = 0;
		TArray<FVein> Veins;
	};

	// Every thread keeps its own cache, so meshing on other threads stays safe.
	thread_local FVeinCacheEntry GVeinCache[VeinCacheSize];

	// Returns all veins that can reach the region (Qx, Qy, Qz) of VeinRegionSize meters.
	const TArray<FVein>& GetRegionVeins(int32 Seed, int32 Qx, int32 Qy, int32 Qz)
	{
		const uint32 Slot = HashCombine(HashCombine(HashCombine(::GetTypeHash(Seed), ::GetTypeHash(Qx)), ::GetTypeHash(Qy)), ::GetTypeHash(Qz)) & uint32(VeinCacheSize - 1);
		FVeinCacheEntry& Entry = GVeinCache[Slot];
		if (Entry.bValid && Entry.Seed == Seed && Entry.Qx == Qx && Entry.Qy == Qy && Entry.Qz == Qz)
		{
			return Entry.Veins;
		}

		Entry.bValid = true;
		Entry.Seed = Seed;
		Entry.Qx = Qx;
		Entry.Qy = Qy;
		Entry.Qz = Qz;
		Entry.Veins.Reset();

		const FVector RegionMin(double(Qx) * VeinRegionSize, double(Qy) * VeinRegionSize, double(Qz) * VeinRegionSize);
		const FVector RegionMax = RegionMin + FVector(VeinRegionSize);

		const int32 LoX = FMath::FloorToInt32((RegionMin.X - VeinMaxReach) / CellSizeMeters);
		const int32 LoY = FMath::FloorToInt32((RegionMin.Y - VeinMaxReach) / CellSizeMeters);
		const int32 LoZ = FMath::FloorToInt32((RegionMin.Z - VeinMaxReach) / CellSizeMeters);
		const int32 HiX = FMath::FloorToInt32((RegionMax.X + VeinMaxReach) / CellSizeMeters);
		const int32 HiY = FMath::FloorToInt32((RegionMax.Y + VeinMaxReach) / CellSizeMeters);
		const int32 HiZ = FMath::FloorToInt32((RegionMax.Z + VeinMaxReach) / CellSizeMeters);

		for (int32 Cx = LoX; Cx <= HiX; ++Cx)
		{
			for (int32 Cy = LoY; Cy <= HiY; ++Cy)
			{
				for (int32 Cz = LoZ; Cz <= HiZ; ++Cz)
				{
					for (int32 VeinSlot = 0; VeinSlot < VeinsPerCell; ++VeinSlot)
					{
						FVein Vein;
						if (!MakeVein(Seed, Cx, Cy, Cz, VeinSlot, Vein))
						{
							continue;
						}
						if (DistSqToBox(Vein.Centre, RegionMin, RegionMax) > Vein.BoundSq)
						{
							continue;
						}
						Entry.Veins.Add(Vein);
					}
				}
			}
		}
		return Entry.Veins;
	}

	// Smooth 3D value noise with results between -1 and 1.
	double ValueNoise3(double X, double Y, double Z, int32 Seed)
	{
		const int32 Ix = FMath::FloorToInt32(X);
		const int32 Iy = FMath::FloorToInt32(Y);
		const int32 Iz = FMath::FloorToInt32(Z);
		const double Fx = X - double(Ix);
		const double Fy = Y - double(Iy);
		const double Fz = Z - double(Iz);

		auto Smooth = [](double T) { return T * T * (3.0 - 2.0 * T); };
		const double Sx = Smooth(Fx);
		const double Sy = Smooth(Fy);
		const double Sz = Smooth(Fz);

		auto Corner = [&](int32 Dx, int32 Dy, int32 Dz)
			{
				return Unit(HashCell(Ix + Dx, Iy + Dy, Iz + Dz, Seed, 11)) * 2.0 - 1.0;
			};

		const double X00 = FMath::Lerp(Corner(0, 0, 0), Corner(1, 0, 0), Sx);
		const double X10 = FMath::Lerp(Corner(0, 1, 0), Corner(1, 1, 0), Sx);
		const double X01 = FMath::Lerp(Corner(0, 0, 1), Corner(1, 0, 1), Sx);
		const double X11 = FMath::Lerp(Corner(0, 1, 1), Corner(1, 1, 1), Sx);
		const double Y0 = FMath::Lerp(X00, X10, Sy);
		const double Y1 = FMath::Lerp(X01, X11, Sy);
		return FMath::Lerp(Y0, Y1, Sz);
	}

	// Three noise layers on a unit direction: large shape, medium bumps, small bumps.
	double Fbm(const FVector& D, int32 Seed)
	{
		const double Freqs[3] = { 1.3, 2.6, 5.2 };
		const double Weights[3] = { 1.0, 0.5, 0.25 };
		double Sum = 0.0;
		for (int32 i = 0; i < 3; ++i)
		{
			const double F = Freqs[i];
			Sum += Weights[i] * ValueNoise3(D.X * F + 7.3 * i, D.Y * F + 3.1 * i, D.Z * F + 5.7 * i, Seed);
		}
		return Sum / 1.75;
	}

	struct FCrater
	{
		FVector Direction = FVector(0.0, 0.0, 1.0);
		double Radius = 0.0;              // meters along the surface
		double CosAngularRadius = 1.0;
		double Depth = 0.0;               // meters
	};

	// Places broad, shallow craters on the sphere. The same seed always gives the same craters.
	// Craters stay away from the start point (+Z) so the HIVE start zone is not affected.
	TArray<FCrater> MakeCraters(const FOSRMSCraterSettings& Settings, double BaseRadius, int32 Seed)
	{
		TArray<FCrater> Result;
		if (Settings.Count <= 0 || BaseRadius <= 0.0)
		{
			return Result;
		}

		constexpr double KeepClearMeters = 50.0;
		FRandomStream Stream(static_cast<int32>(HashU32(uint32(Seed) * 0x9E3779B1U + 0xC4A7E5u)));
		const int32 MaxAttempts = Settings.Count * 20;

		for (int32 Attempt = 0; Attempt < MaxAttempts && Result.Num() < Settings.Count; ++Attempt)
		{
			const double Z = Stream.FRand() * 2.0 - 1.0;
			const double Phi = Stream.FRand() * 2.0 * UE_DOUBLE_PI;
			const double Rxy = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
			const FVector Direction(Rxy * FMath::Cos(Phi), Rxy * FMath::Sin(Phi), Z);

			// Squared random value: many small craters, few large ones. Larger craters are deeper.
			const double U = Stream.FRand();
			const double Size = U * U;

			FCrater Crater;
			Crater.Direction = Direction;
			Crater.Radius = FMath::Lerp(Settings.MinRadius, Settings.MaxRadius, Size);
			Crater.Depth = FMath::Lerp(Settings.MinDepth, Settings.MaxDepth, Size);
			Crater.CosAngularRadius = FMath::Cos(Crater.Radius / BaseRadius);

			// Distance along the surface from the start point (+Z) to the crater centre.
			const double ArcToStart = FMath::Acos(FMath::Clamp(Direction.Z, -1.0, 1.0)) * BaseRadius;
			if (ArcToStart < Crater.Radius + KeepClearMeters)
			{
				continue;
			}
			Result.Add(Crater);
		}
		return Result;
	}

	// Total depth in meters that all craters take off the surface in direction D (unit vector).
	double CraterDip(const TArray<FCrater>& Craters, const FVector& D, double BaseRadius)
	{
		double Dip = 0.0;
		for (const FCrater& Crater : Craters)
		{
			const double CosAngle = FVector::DotProduct(D, Crater.Direction);
			if (CosAngle < Crater.CosAngularRadius)
			{
				continue;
			}
			const double Arc = FMath::Acos(FMath::Clamp(CosAngle, -1.0, 1.0)) * BaseRadius;
			const double T = Arc / Crater.Radius;
			if (T >= 1.0)
			{
				continue;
			}
			// Smooth bowl: zero slope at the edge, deepest at the centre.
			const double Profile = 1.0 - T * T;
			Dip += Crater.Depth * Profile * Profile;
		}
		return Dip;
	}

	// Fixed craters around the start point (+Z), so they are visible from the HIVE.
	// They are calculated exactly instead of through the shape table, which is too coarse for them.
	struct FNearCrater
	{
		double AngleDegrees;   // direction from the HIVE, 0 = +X
		double Radius;         // meters, centre to rim crest
		double EdgeDistance;   // meters from the start point to the rim crest
		double Depth;          // meters from rim crest to floor
		double RimHeight;      // meters above the surrounding ground
	};

	constexpr FNearCrater GNearCraters[] =
	{
		{ 0.0, 25.0, 20.0,  7.5, 2.0 },
		{ 72.0, 35.0, 35.0, 10.5, 3.0 },
		{ 144.0, 45.0, 30.0, 13.5, 3.5 },
		{ 216.0, 60.0, 60.0, 18.0, 4.5 },
		{ 288.0, 80.0, 90.0, 24.0, 5.0 },
	};

	// Limits of the near craters, used to classify chunks.
	constexpr double NearMaxDepth = 26.0;
	constexpr double NearMaxRim = 8.0;
	constexpr double NearMaxSlope = 0.9;
	// No near crater reaches further than this from the start point.
	constexpr double NearZoneMeters = 500.0;
	// The ground stays untouched inside the first value and gets the full crater shape outside the second.
	constexpr double NearFlatMeters = 8.0;
	constexpr double NearFullMeters = 18.0;

	// Position of direction (X, Y, Z) on a flat map around the start point, in meters.
	bool ToNearMap(double X, double Y, double Z, double BaseRadius, FVector2D& OutPoint, double& OutDistance)
	{
		const FVector D = FVector(X, Y, Z).GetSafeNormal();
		if (D.Z < FMath::Cos(NearZoneMeters / BaseRadius))
		{
			return false;
		}
		OutDistance = FMath::Acos(FMath::Clamp(D.Z, -1.0, 1.0)) * BaseRadius;
		const double Heading = FMath::Atan2(D.Y, D.X);
		OutPoint = FVector2D(FMath::Cos(Heading), FMath::Sin(Heading)) * OutDistance;
		return true;
	}

	// Distance to the crater centre, where 1 is the rim crest. The outline is slightly irregular.
	double CraterT(const FNearCrater& Crater, int32 Index, const FVector2D& Point)
	{
		const double Heading = FMath::DegreesToRadians(Crater.AngleDegrees);
		const FVector2D Centre = FVector2D(FMath::Cos(Heading), FMath::Sin(Heading)) * (Crater.EdgeDistance + Crater.Radius);
		const FVector2D Delta = Point - Centre;
		const double Around = FMath::Atan2(Delta.Y, Delta.X);
		const double Wobble = 1.0
			+ 0.06 * FMath::Sin(3.0 * Around + 1.7 * Index)
			+ 0.04 * FMath::Sin(5.0 * Around + 4.1 * Index);
		return Delta.Size() / (Crater.Radius * Wobble);
	}

	// Height change in meters caused by the near craters in direction (X, Y, Z).
	double NearCraterOffset(double X, double Y, double Z, double BaseRadius)
	{
		FVector2D Point;
		double Distance = 0.0;
		if (!ToNearMap(X, Y, Z, BaseRadius, Point, Distance))
		{
			return 0.0;
		}

		double Height = 0.0;
		for (int32 i = 0; i < UE_ARRAY_COUNT(GNearCraters); ++i)
		{
			const FNearCrater& Crater = GNearCraters[i];
			const double T = CraterT(Crater, i, Point);
			if (T < 1.0)
			{
				// Bowl: parabola from the floor up to the sharp rim crest.
				Height += Crater.RimHeight - Crater.Depth * (1.0 - T * T);
			}
			else if (T < 2.0)
			{
				// Outer slope: fades out one radius beyond the rim.
				Height += Crater.RimHeight * (2.0 - T) * (2.0 - T);
			}
		}
		return Height * FMath::SmoothStep(NearFlatMeters, NearFullMeters, Distance);
	}

	// Brightness factor: darker crater floor, lighter rim.
	double NearCraterShade(double X, double Y, double Z, double BaseRadius)
	{
		FVector2D Point;
		double Distance = 0.0;
		if (!ToNearMap(X, Y, Z, BaseRadius, Point, Distance))
		{
			return 1.0;
		}

		double Shade = 1.0;
		for (int32 i = 0; i < UE_ARRAY_COUNT(GNearCraters); ++i)
		{
			const double T = CraterT(GNearCraters[i], i, Point);
			if (T < 0.8)
			{
				Shade *= FMath::Lerp(0.78, 0.95, FMath::SmoothStep(0.5, 0.8, T));
			}
			else if (T < 1.0)
			{
				Shade *= FMath::Lerp(0.95, 1.18, FMath::SmoothStep(0.8, 1.0, T));
			}
			else if (T < 1.5)
			{
				Shade *= FMath::Lerp(1.18, 1.0, FMath::SmoothStep(1.0, 1.5, T));
			}
		}
		return Shade;
	}
}

namespace
{
	// Rocks on the surface. They are solid blocks, so they can be mined.
	constexpr double RockCellMeters = 14.14;      // grid of one candidate rock per 200 m2
	constexpr double RockKeepShare = 0.7;         // share of the candidates used: about one rock per 290 m2
	constexpr double RockMinRadius = 0.75;        // diameter 1.5 m
	constexpr double RockMaxRadius = 4.0;         // diameter 8 m
	constexpr double RockClearMeters = 20.0;      // no rocks around the HIVE and the robot start positions
	constexpr double RockHeightShare = 0.75;      // rocks are flatter than they are wide
	constexpr double RockSink = 0.3;              // centre height above the ground, share of the radius
	constexpr double RockMaxHeight = 7.0;         // no rock sticks out further than this
	constexpr double RockMaxReach = 5.5;          // largest distance from centre to outline
}

FVector4 FOSRMSVoxelWorld::GetRockCell(const FIntVector& Cell) const
{
	if (const FVector4* Found = RockCells.Find(Cell))
	{
		return *Found;
	}
	if (RockCells.Num() > 200000)
	{
		RockCells.Reset();
	}

	// X, Y, Z = centre in meters, W = radius. Radius 0 means no rock in this cell.
	FVector4 Rock(0.0, 0.0, 0.0, 0.0);
	const FVector Candidate = FVector(
		double(Cell.X) + Unit(HashCell(Cell.X, Cell.Y, Cell.Z, Seed, 41)),
		double(Cell.Y) + Unit(HashCell(Cell.X, Cell.Y, Cell.Z, Seed, 42)),
		double(Cell.Z) + Unit(HashCell(Cell.X, Cell.Y, Cell.Z, Seed, 43))) * RockCellMeters;

	const FVector Up = Candidate.GetSafeNormal();
	if (!Up.IsNearlyZero())
	{
		const double Ground = SurfaceRadiusAt(Up.X, Up.Y, Up.Z);
		const FVector Point = Up * Ground;

		// Only keep the rock if the point on the surface still lies in this cell.
		const bool bInCell = FMath::FloorToInt32(Point.X / RockCellMeters) == Cell.X
			&& FMath::FloorToInt32(Point.Y / RockCellMeters) == Cell.Y
			&& FMath::FloorToInt32(Point.Z / RockCellMeters) == Cell.Z;

		// Cubed random value: mostly small rocks, few large ones.
		const double Size = Unit(HashCell(Cell.X, Cell.Y, Cell.Z, Seed, 44));
		const double Radius = FMath::Lerp(RockMinRadius, RockMaxRadius, Size * Size * Size);
		const double FromStart = FMath::Acos(FMath::Clamp(Up.Z, -1.0, 1.0)) * RadiusMeters;

		if (bInCell && FromStart > RockClearMeters + Radius
			&& Unit(HashCell(Cell.X, Cell.Y, Cell.Z, Seed, 46)) < RockKeepShare)
		{
			const FVector Centre = Up * (Ground + RockSink * Radius);
			Rock = FVector4(Centre.X, Centre.Y, Centre.Z, Radius);
		}
	}

	RockCells.Add(Cell, Rock);
	return Rock;
}

void FOSRMSVoxelWorld::GetRocksNearTop(double RangeMeters, TArray<FVector4>& OutRocks) const
{
	OutRocks.Reset();
	if (ShapeAmplitude <= 0.0)
	{
		return;
	}
	const int32 Cells = FMath::CeilToInt32(RangeMeters / RockCellMeters);
	for (int32 X = -Cells; X <= Cells; ++X)
	{
		for (int32 Y = -Cells; Y <= Cells; ++Y)
		{
			const double Px = (double(X) + 0.5) * RockCellMeters;
			const double Py = (double(Y) + 0.5) * RockCellMeters;
			if (Px * Px + Py * Py > RangeMeters * RangeMeters)
			{
				continue;
			}
			// Find the height of the surface above this column of cells.
			double Pz = RadiusMeters;
			for (int32 i = 0; i < 4; ++i)
			{
				const double Radius = SurfaceRadiusAt(Px, Py, Pz);
				Pz = FMath::Sqrt(FMath::Max(Radius * Radius - Px * Px - Py * Py, 0.0));
			}
			const int32 Z = FMath::FloorToInt32(Pz / RockCellMeters);
			for (int32 Dz = -1; Dz <= 1; ++Dz)
			{
				const FVector4 Rock = GetRockCell(FIntVector(X, Y, Z + Dz));
				if (Rock.W > 0.0)
				{
					OutRocks.Add(Rock);
				}
			}
		}
	}
}

double FOSRMSVoxelWorld::RockDepth(const FVector& Position) const
{
	const FIntVector Lo(
		FMath::FloorToInt32((Position.X - RockMaxReach) / RockCellMeters),
		FMath::FloorToInt32((Position.Y - RockMaxReach) / RockCellMeters),
		FMath::FloorToInt32((Position.Z - RockMaxReach) / RockCellMeters));
	const FIntVector Hi(
		FMath::FloorToInt32((Position.X + RockMaxReach) / RockCellMeters),
		FMath::FloorToInt32((Position.Y + RockMaxReach) / RockCellMeters),
		FMath::FloorToInt32((Position.Z + RockMaxReach) / RockCellMeters));

	double Best = -1.0;
	for (int32 X = Lo.X; X <= Hi.X; ++X)
	{
		for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
		{
			for (int32 Z = Lo.Z; Z <= Hi.Z; ++Z)
			{
				const FVector4 Rock = GetRockCell(FIntVector(X, Y, Z));
				const double Radius = Rock.W;
				if (Radius <= 0.0)
				{
					continue;
				}
				const FVector Centre(Rock.X, Rock.Y, Rock.Z);
				const FVector Delta = Position - Centre;
				if (Delta.SizeSquared() > RockMaxReach * RockMaxReach)
				{
					continue;
				}
				const FVector Up = Centre.GetSafeNormal();
				const double Height = FVector::DotProduct(Delta, Up);
				const double Side = (Delta - Up * Height).Size();
				const double Outline = FMath::Sqrt(FMath::Square(Side / Radius) + FMath::Square(Height / (Radius * RockHeightShare)));
				// Noise makes the rock angular instead of a smooth ball.
				const double Rough = 1.0 + 0.25 * ValueNoise3(Position.X * 0.9, Position.Y * 0.9, Position.Z * 0.9, Seed + 7);
				Best = FMath::Max(Best, (1.0 - Outline * Rough) * Radius * RockHeightShare);
			}
		}
	}
	return Best;
}

FOSRMSVoxelWorld::FOSRMSVoxelWorld(double InRadiusMeters, int32 InSeed, double InShapeAmplitude, const FOSRMSCraterSettings& InCraters)
	: RadiusMeters(InRadiusMeters)
	, Seed(InSeed)
	, ShapeAmplitude(FMath::Clamp(InShapeAmplitude, 0.0, 0.4))
	, RadiusMin(InRadiusMeters)
	, RadiusMax(InRadiusMeters)
	, Craters(InCraters)
{
	if (ShapeAmplitude > 0.0)
	{
		BuildShapeTable();
	}
}

void FOSRMSVoxelWorld::BuildShapeTable()
{
	const int32 N = OSRMSVoxelConstants::ShapeTableSize;
	const int32 Total = 6 * N * N;
	ShapeTable.SetNumUninitialized(Total);

	TArray<FVector> Dirs;
	TArray<double> Radii;
	Dirs.SetNumUninitialized(Total);
	Radii.SetNumUninitialized(Total);

	// The top (+Z) stays at the base radius.
	const TArray<FCrater> CraterList = MakeCraters(Craters, RadiusMeters, Seed);
	const double Reference = Fbm(FVector(0.0, 0.0, 1.0), Seed);
	double Lowest = 1.0e30;
	double Highest = 0.0;

	for (int32 Face = 0; Face < 6; ++Face)
	{
		for (int32 J = 0; J < N; ++J)
		{
			for (int32 I = 0; I < N; ++I)
			{
				const double U = double(I) / double(N - 1) * 2.0 - 1.0;
				const double V = double(J) / double(N - 1) * 2.0 - 1.0;
				FVector D;
				switch (Face)
				{
				case 0:  D = FVector(1.0, U, V); break;
				case 1:  D = FVector(-1.0, U, V); break;
				case 2:  D = FVector(U, 1.0, V); break;
				case 3:  D = FVector(U, -1.0, V); break;
				case 4:  D = FVector(U, V, 1.0); break;
				default: D = FVector(U, V, -1.0); break;
				}
				D = D.GetSafeNormal();

				const double R = RadiusMeters * (1.0 + ShapeAmplitude * (Fbm(D, Seed) - Reference)) - CraterDip(CraterList, D, RadiusMeters);
				const int32 Index = Face * N * N + J * N + I;
				Dirs[Index] = D;
				Radii[Index] = R;
				ShapeTable[Index] = float(R);
				Lowest = FMath::Min(Lowest, R);
				Highest = FMath::Max(Highest, R);
			}
		}
	}

	double MaxSlope = 0.0;
	for (int32 Face = 0; Face < 6; ++Face)
	{
		for (int32 J = 0; J < N; ++J)
		{
			for (int32 I = 0; I < N; ++I)
			{
				const int32 Index = Face * N * N + J * N + I;
				if (I + 1 < N)
				{
					const int32 Next = Index + 1;
					const double Chord = (Dirs[Index] - Dirs[Next]).Size() * RadiusMeters;
					if (Chord > KINDA_SMALL_NUMBER)
					{
						MaxSlope = FMath::Max(MaxSlope, FMath::Abs(Radii[Index] - Radii[Next]) / Chord);
					}
				}
				if (J + 1 < N)
				{
					const int32 Next = Index + N;
					const double Chord = (Dirs[Index] - Dirs[Next]).Size() * RadiusMeters;
					if (Chord > KINDA_SMALL_NUMBER)
					{
						MaxSlope = FMath::Max(MaxSlope, FMath::Abs(Radii[Index] - Radii[Next]) / Chord);
					}
				}
			}
		}
	}

	// Include the near craters in the limits used to classify chunks.
	RadiusMin = Lowest - 1.0 - NearMaxDepth;
	RadiusMax = Highest + 1.0 + NearMaxRim + RockMaxHeight;
	SlopeBound = (MaxSlope + NearMaxSlope) * 1.5;

	UE_LOG(LogOSRMSVoxel, Log, TEXT("Craters: %d of %d placed."), CraterList.Num(), Craters.Count);
	for (int32 i = 0; i < CraterList.Num(); ++i)
	{
		const FCrater& Crater = CraterList[i];
		const double SurfaceRadius = SurfaceRadiusAt(Crater.Direction.X, Crater.Direction.Y, Crater.Direction.Z);
		const FVector ViewCm = (Crater.Direction * (SurfaceRadius + 150.0)) * 100.0 + OSRMSAsteroidCentreWorldCm();
		UE_LOG(LogOSRMSVoxel, Log, TEXT("Crater %d: radius %.0f m, depth %.0f m, camera position X=%.0f Y=%.0f Z=%.0f (cm)"),
			i, Crater.Radius, Crater.Depth, ViewCm.X, ViewCm.Y, ViewCm.Z);
	}
}

double FOSRMSVoxelWorld::SurfaceRadiusAt(double X, double Y, double Z) const
{
	const double Ax = FMath::Abs(X);
	const double Ay = FMath::Abs(Y);
	const double Az = FMath::Abs(Z);

	int32 Face;
	double Major;
	double U;
	double V;
	if (Ax >= Ay && Ax >= Az)
	{
		Major = Ax; Face = (X > 0.0) ? 0 : 1; U = Y; V = Z;
	}
	else if (Ay >= Az)
	{
		Major = Ay; Face = (Y > 0.0) ? 2 : 3; U = X; V = Z;
	}
	else
	{
		Major = Az; Face = (Z > 0.0) ? 4 : 5; U = X; V = Y;
	}
	if (Major <= 0.0)
	{
		return RadiusMeters;
	}
	U /= Major;
	V /= Major;

	const int32 N = OSRMSVoxelConstants::ShapeTableSize;
	const double Fu = (U * 0.5 + 0.5) * double(N - 1);
	const double Fv = (V * 0.5 + 0.5) * double(N - 1);
	const int32 I0 = FMath::Clamp(FMath::FloorToInt32(Fu), 0, N - 2);
	const int32 J0 = FMath::Clamp(FMath::FloorToInt32(Fv), 0, N - 2);
	const double Tu = Fu - double(I0);
	const double Tv = Fv - double(J0);

	const float* Base = ShapeTable.GetData() + Face * N * N;
	const double R00 = Base[J0 * N + I0];
	const double R10 = Base[J0 * N + I0 + 1];
	const double R01 = Base[(J0 + 1) * N + I0];
	const double R11 = Base[(J0 + 1) * N + I0 + 1];
	return FMath::Lerp(FMath::Lerp(R00, R10, Tu), FMath::Lerp(R01, R11, Tu), Tv)
		+ NearCraterOffset(X, Y, Z, RadiusMeters);
}

double FOSRMSVoxelWorld::GetSurfaceRadius(const FVector& Direction) const
{
	if (ShapeAmplitude <= 0.0)
	{
		return RadiusMeters;
	}
	return SurfaceRadiusAt(Direction.X, Direction.Y, Direction.Z);
}

float FOSRMSVoxelWorld::GetCraterShade(const FVector& PositionMeters) const
{
	if (ShapeAmplitude <= 0.0)
	{
		return 1.0f;
	}
	return float(NearCraterShade(PositionMeters.X, PositionMeters.Y, PositionMeters.Z, RadiusMeters));
}

FOSRMSBlockCoord FOSRMSVoxelWorld::WorldMetersToBlock(const FVector& Meters)
{
	return FOSRMSBlockCoord(
		FMath::FloorToInt32(Meters.X),
		FMath::FloorToInt32(Meters.Y),
		FMath::FloorToInt32(Meters.Z));
}

bool FOSRMSVoxelWorld::IsInsideAsteroid(const FOSRMSBlockCoord& Coord) const
{
	const double Cx = double(Coord.X) + 0.5;
	const double Cy = double(Coord.Y) + 0.5;
	const double Cz = double(Coord.Z) + 0.5;
	const double DistSq = Cx * Cx + Cy * Cy + Cz * Cz;
	if (ShapeAmplitude <= 0.0)
	{
		return DistSq <= RadiusMeters * RadiusMeters;
	}
	const double R = SurfaceRadiusAt(Cx, Cy, Cz);
	if (DistSq <= R * R)
	{
		return true;
	}
	// Above the ground a block can still be part of a rock.
	const double Above = FMath::Sqrt(DistSq) - R;
	return Above < RockMaxHeight + 2.0 && RockDepth(FVector(Cx, Cy, Cz)) >= 0.0;
}

bool FOSRMSVoxelWorld::IsRemoved(const FOSRMSBlockCoord& Coord) const
{
	const FOSRMSChunkEdits* Edits = EditChunks.Find(FOSRMSChunkCoord::FromBlock(Coord));
	if (!Edits)
	{
		return false;
	}
	if (Edits->bAllRemoved)
	{
		return true;
	}
	const uint32 Index = LocalIndex(Coord);
	return (Edits->Bits[Index >> 5] & (1u << (Index & 31))) != 0;
}

EOSRMSBlockState FOSRMSVoxelWorld::GetBlockState(const FOSRMSBlockCoord& Coord) const
{
	if (!IsInsideAsteroid(Coord))
	{
		return EOSRMSBlockState::Outside;
	}
	return IsRemoved(Coord) ? EOSRMSBlockState::Removed : EOSRMSBlockState::Solid;
}

FOSRMSBlockComposition FOSRMSVoxelWorld::GetComposition(const FOSRMSBlockCoord& Coord) const
{
	const FVector P(double(Coord.X) + 0.5, double(Coord.Y) + 0.5, double(Coord.Z) + 0.5);
	const TArray<FVein>& Veins = GetRegionVeins(
		Seed,
		Coord.X >> VeinRegionShift,
		Coord.Y >> VeinRegionShift,
		Coord.Z >> VeinRegionShift);

	// Find the vein this block lies deepest in, relative to the size of that vein.
	double BestT = 2.0;
	EVeinType BestType = EVeinType::None;
	for (const FVein& Vein : Veins)
	{
		if (FVector::DistSquared(Vein.Centre, P) > Vein.BoundSq)
		{
			continue;
		}
		const double T = VeinDistance(Vein, P);
		if (T < BestT)
		{
			BestT = T;
			BestType = Vein.Type;
		}
	}

	// Outside veins a block keeps the default composition of FOSRMSBlockComposition.
	FOSRMSBlockComposition C;
	if (BestT > 1.0)
	{
		return C;
	}

	auto Set = [&C](int32 Rock, int32 Silicate, int32 Iron, int32 Carbon, int32 Copper, int32 Nickel, int32 Titanium, int32 Hydrated, int32 Uranium)
		{
			C.Rock = uint8(Rock);
			C.SilicateRock = uint8(Silicate);
			C.IronOre = uint8(Iron);
			C.Carbon = uint8(Carbon);
			C.CopperOre = uint8(Copper);
			C.NickelMaterial = uint8(Nickel);
			C.TitaniumMinerals = uint8(Titanium);
			C.HydratedMinerals = uint8(Hydrated);
			C.Uranium = uint8(Uranium);
		};

	// Inside a vein the rock is split about 60/40 over Rock and SilicateRock; every row adds up to 100.
	const bool bCore = BestT <= 0.5;
	switch (BestType)
	{
	case EVeinType::Iron:
		if (bCore) { Set(24, 16, 60, 0, 0, 0, 0, 0, 0); }
		else { Set(35, 25, 35, 5, 0, 0, 0, 0, 0); }
		break;
	case EVeinType::Carbon:
		if (bCore) { Set(24, 16, 0, 60, 0, 0, 0, 0, 0); }
		else { Set(35, 25, 0, 40, 0, 0, 0, 0, 0); }
		break;
	case EVeinType::Copper:
		if (bCore) { Set(24, 16, 0, 0, 60, 0, 0, 0, 0); }
		else { Set(39, 26, 0, 0, 35, 0, 0, 0, 0); }
		break;
	case EVeinType::Nickel:
		if (bCore) { Set(24, 16, 10, 0, 0, 50, 0, 0, 0); }
		else { Set(36, 24, 10, 0, 0, 30, 0, 0, 0); }
		break;
	case EVeinType::Titanium:
		if (bCore) { Set(30, 20, 0, 0, 0, 0, 50, 0, 0); }
		else { Set(42, 28, 0, 0, 0, 0, 30, 0, 0); }
		break;
	case EVeinType::Hydrated:
		if (bCore) { Set(30, 20, 0, 0, 0, 0, 0, 50, 0); }
		else { Set(42, 28, 0, 0, 0, 0, 0, 30, 0); }
		break;
	case EVeinType::Uranium:
		Set(57, 38, 0, 0, 0, 0, 0, 0, 5);
		break;
	default:
		break;
	}
	return C;
}

bool FOSRMSVoxelWorld::RemoveBlock(const FOSRMSBlockCoord& Coord)
{
	if (GetBlockState(Coord) != EOSRMSBlockState::Solid)
	{
		return false;
	}
	if (IsProtected(Coord))
	{
		return false;
	}

	using namespace OSRMSVoxelConstants;
	FOSRMSChunkEdits& Edits = EditChunks.FindOrAdd(FOSRMSChunkCoord::FromBlock(Coord));
	if (Edits.Bits.Num() == 0)
	{
		Edits.Bits.Reserve(WordsPerChunk);
		Edits.Bits.SetNumZeroed(WordsPerChunk);
	}

	const uint32 Index = LocalIndex(Coord);
	Edits.Bits[Index >> 5] |= (1u << (Index & 31));
	++Edits.RemovedCount;
	++TotalRemoved;
	++EditVersion;

	if (Edits.RemovedCount >= BlocksPerChunk)
	{
		Edits.bAllRemoved = true;
		Edits.Bits.Empty();
	}
	return true;
}
bool FOSRMSVoxelWorld::HasEditsNear(const FOSRMSChunkCoord& Chunk) const
{
	for (int32 Dx = -1; Dx <= 1; ++Dx)
	{
		for (int32 Dy = -1; Dy <= 1; ++Dy)
		{
			for (int32 Dz = -1; Dz <= 1; ++Dz)
			{
				if (EditChunks.Contains(FOSRMSChunkCoord(Chunk.X + Dx, Chunk.Y + Dy, Chunk.Z + Dz)))
				{
					return true;
				}
			}
		}
	}
	return false;
}

EOSRMSChunkClass FOSRMSVoxelWorld::ClassifyChunk(const FOSRMSChunkCoord& Chunk) const
{
	const FOSRMSBlockCoord Min = Chunk.MinBlock();
	const double Half = double(OSRMSVoxelConstants::ChunkSize) * 0.5;
	const FVector Centre(double(Min.X) + Half, double(Min.Y) + Half, double(Min.Z) + Half);
	const double Dc = Centre.Size();
	const double HalfDiag = Half * 1.7320508075688772;
	// The smooth surface reaches a few blocks beyond the chunk, so keep a safety margin.
	const double Margin = 4.0;

	double RLow = RadiusMeters;
	double RHigh = RadiusMeters;
	if (ShapeAmplitude > 0.0)
	{
		RLow = RadiusMin;
		RHigh = RadiusMax;
		if (Dc > 3.0 * HalfDiag)
		{
			const double Rc = SurfaceRadiusAt(Centre.X, Centre.Y, Centre.Z);
			const double Arc = HalfDiag / (Dc - HalfDiag);
			const double M = SlopeBound * RadiusMeters * Arc + 1.0;
			RLow = Rc - M;
			RHigh = Rc + M;
		}
	}

	// Rocks stick out above the ground.
	if (ShapeAmplitude > 0.0)
	{
		RHigh += RockMaxHeight;
	}

	if (Dc - HalfDiag > RHigh + Margin)
	{
		return EOSRMSChunkClass::Empty;
	}
	if (Dc + HalfDiag < RLow - Margin && !HasEditsNear(Chunk))
	{
		return EOSRMSChunkClass::Solid;
	}
	return EOSRMSChunkClass::Mixed;
}

SIZE_T FOSRMSVoxelWorld::GetEditMemoryBytes() const
{
	SIZE_T Bytes = EditChunks.GetAllocatedSize();
	for (const TPair<FOSRMSChunkCoord, FOSRMSChunkEdits>& Pair : EditChunks)
	{
		Bytes += Pair.Value.Bits.GetAllocatedSize();
	}
	return Bytes;
}

namespace
{
	constexpr uint32 EditFileMagic = 0x4D53524F;
	constexpr int32 EditFileVersion = 1;
}

void FOSRMSVoxelWorld::ClearEdits()
{
	EditChunks.Empty();
	TotalRemoved = 0;
	++EditVersion;
}

bool FOSRMSVoxelWorld::SaveEdits(const FString& FilePath, FString& OutMessage) const
{
	FArrayWriter Writer;
	uint32 Magic = EditFileMagic;
	int32 Version = EditFileVersion;
	double Base = RadiusMeters;
	int32 SeedValue = Seed;
	double Amplitude = ShapeAmplitude;
	int32 ChunkCount = EditChunks.Num();
	Writer << Magic << Version << Base << SeedValue << Amplitude << ChunkCount;

	for (const TPair<FOSRMSChunkCoord, FOSRMSChunkEdits>& Pair : EditChunks)
	{
		int32 X = Pair.Key.X;
		int32 Y = Pair.Key.Y;
		int32 Z = Pair.Key.Z;
		uint8 bAll = Pair.Value.bAllRemoved ? 1 : 0;
		Writer << X << Y << Z << bAll;
		if (!bAll)
		{
			TArray<uint32> Bits = Pair.Value.Bits;
			Writer << Bits;
		}
	}

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(FilePath), true);
	if (!FFileHelper::SaveArrayToFile(Writer, *FilePath))
	{
		OutMessage = TEXT("The file could not be written.");
		return false;
	}
	OutMessage = FString::Printf(TEXT("%d chunks saved, %d blocks removed, %lld bytes"),
		ChunkCount, TotalRemoved, int64(Writer.Num()));
	return true;
}

bool FOSRMSVoxelWorld::LoadEdits(const FString& FilePath, FString& OutMessage)
{
	TArray<uint8> Data;
	if (!FFileHelper::LoadFileToArray(Data, *FilePath))
	{
		OutMessage = TEXT("File not found or not readable.");
		return false;
	}

	FMemoryReader Reader(Data);
	uint32 Magic = 0;
	int32 Version = 0;
	double Base = 0.0;
	int32 SeedValue = 0;
	double Amplitude = 0.0;
	int32 ChunkCount = 0;
	Reader << Magic << Version << Base << SeedValue << Amplitude << ChunkCount;

	if (Reader.IsError() || Magic != EditFileMagic)
	{
		OutMessage = TEXT("This is not a valid edit file.");
		return false;
	}
	if (Version != EditFileVersion)
	{
		OutMessage = TEXT("Unknown file version.");
		return false;
	}
	if (!FMath::IsNearlyEqual(Base, RadiusMeters, 1.0e-6) || SeedValue != Seed || !FMath::IsNearlyEqual(Amplitude, ShapeAmplitude, 1.0e-9))
	{
		OutMessage = TEXT("The file belongs to a different world (radius, seed or shape).");
		return false;
	}
	if (ChunkCount < 0 || ChunkCount > 50000000)
	{
		OutMessage = TEXT("The file is corrupt (chunk count).");
		return false;
	}

	using namespace OSRMSVoxelConstants;
	TMap<FOSRMSChunkCoord, FOSRMSChunkEdits> Loaded;
	int32 Total = 0;
	for (int32 i = 0; i < ChunkCount; ++i)
	{
		int32 X = 0;
		int32 Y = 0;
		int32 Z = 0;
		uint8 bAll = 0;
		Reader << X << Y << Z << bAll;
		if (Reader.IsError())
		{
			OutMessage = TEXT("The file is truncated or corrupt.");
			return false;
		}

		FOSRMSChunkEdits Edits;
		if (bAll)
		{
			Edits.bAllRemoved = true;
			Edits.RemovedCount = BlocksPerChunk;
		}
		else
		{
			Reader << Edits.Bits;
			if (Reader.IsError() || Edits.Bits.Num() != WordsPerChunk)
			{
				OutMessage = TEXT("The file is truncated or corrupt.");
				return false;
			}
			int32 Count = 0;
			for (uint32 Word : Edits.Bits)
			{
				Count += int32(FMath::CountBits(Word));
			}
			Edits.RemovedCount = Count;
		}
		Total += Edits.RemovedCount;
		Loaded.Add(FOSRMSChunkCoord(X, Y, Z), MoveTemp(Edits));
	}

	EditChunks = MoveTemp(Loaded);
	TotalRemoved = Total;
	++EditVersion;
	OutMessage = FString::Printf(TEXT("%d chunks loaded, %d blocks removed"), ChunkCount, TotalRemoved);
	return true;
}

double FOSRMSVoxelWorld::GetSurfaceField(const FOSRMSBlockCoord& Coord) const
{
	// Removed blocks are air.
	if (IsRemoved(Coord))
	{
		return 0.0;
	}

	// Distance below the analytic surface, mapped to a field where 0.5 lies exactly on the surface.
	const double Cx = double(Coord.X) + 0.5;
	const double Cy = double(Coord.Y) + 0.5;
	const double Cz = double(Coord.Z) + 0.5;
	const double Dist = FMath::Sqrt(Cx * Cx + Cy * Cy + Cz * Cz);
	const double R = (ShapeAmplitude > 0.0) ? SurfaceRadiusAt(Cx, Cy, Cz) : RadiusMeters;
	double Depth = R - Dist;
	if (ShapeAmplitude > 0.0 && Depth < 1.0 && Depth > -(RockMaxHeight + 2.0))
	{
		Depth = FMath::Max(Depth, RockDepth(FVector(Cx, Cy, Cz)));
	}
	return 0.5 + 0.5 * FMath::Clamp(Depth, -1.0, 1.0);
}

void FOSRMSVoxelWorld::AddProtectedBox(const FOSRMSProtectedBox& Box)
{
	ProtectedBoxes.Add(Box);
}

void FOSRMSVoxelWorld::ClearProtectedBoxes()
{
	ProtectedBoxes.Reset();
}

bool FOSRMSVoxelWorld::IsProtected(const FOSRMSBlockCoord& Coord) const
{
	if (ProtectedBoxes.Num() == 0)
	{
		return false;
	}

	const FVector P(double(Coord.X) + 0.5, double(Coord.Y) + 0.5, double(Coord.Z) + 0.5);
	for (const FOSRMSProtectedBox& Box : ProtectedBoxes)
	{
		const FVector D = P - Box.Centre;
		if (FMath::Abs(FVector::DotProduct(D, Box.AxisX)) <= Box.HalfExtents.X
			&& FMath::Abs(FVector::DotProduct(D, Box.AxisY)) <= Box.HalfExtents.Y
			&& FMath::Abs(FVector::DotProduct(D, Box.AxisZ)) <= Box.HalfExtents.Z)
		{
			return true;
		}
	}
	return false;
}