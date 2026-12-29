#include "OSRMSSurfacePath.h"
#include "Algo/Reverse.h"

namespace
{
	constexpr double BodyHalfHeight = 0.5;   // meters
	constexpr int32 MaxExpandedCells = 60000; // search limit, so one search cannot stall the game
	constexpr int32 NearestRadius = 4;        // cells searched around a start or goal that is not walkable
	constexpr double RobotHalfWidth = 0.5;    // meters, kept free around blocked boxes
	constexpr double AvoidRadius = 1.2;       // meters around another robot
	constexpr double AvoidCost = 30.0;        // a detour up to about this many meters counts as room to go around

	TArray<FOSRMSProtectedBox> GBlockedBoxes;

	bool IsBlocked(const FVector& P)
	{
		for (const FOSRMSProtectedBox& Box : GBlockedBoxes)
		{
			const FVector Delta = P - Box.Centre;
			if (FMath::Abs(FVector::DotProduct(Delta, Box.AxisX)) < Box.HalfExtents.X + RobotHalfWidth
				&& FMath::Abs(FVector::DotProduct(Delta, Box.AxisY)) < Box.HalfExtents.Y + RobotHalfWidth
				&& FMath::Abs(FVector::DotProduct(Delta, Box.AxisZ)) < Box.HalfExtents.Z + RobotHalfWidth)
			{
				return true;
			}
		}
		return false;
	}

	// Remembers which cells are solid during one search.
	struct FSolidCache
	{
		explicit FSolidCache(const FOSRMSVoxelWorld& InWorld) : World(InWorld) {}

		bool IsSolid(const FIntVector& C)
		{
			if (const bool* Found = Cells.Find(C))
			{
				return *Found;
			}
			const bool bSolid = World.GetSurfaceField(FOSRMSBlockCoord(C.X, C.Y, C.Z)) >= 0.5;
			Cells.Add(C, bSolid);
			return bSolid;
		}

		// A robot can be in an air cell that touches rock on any side, edge or corner.
		bool IsWalkable(const FIntVector& C)
		{
			if (IsSolid(C) || IsBlocked(FVector(double(C.X) + 0.5, double(C.Y) + 0.5, double(C.Z) + 0.5)))
			{
				return false;
			}
			for (int32 X = -1; X <= 1; ++X)
			{
				for (int32 Y = -1; Y <= 1; ++Y)
				{
					for (int32 Z = -1; Z <= 1; ++Z)
					{
						if (IsSolid(C + FIntVector(X, Y, Z)))
						{
							return true;
						}
					}
				}
			}
			return false;
		}

		const FOSRMSVoxelWorld& World;
		TMap<FIntVector, bool> Cells;
	};

	FVector CellCentre(const FIntVector& C)
	{
		return FVector(double(C.X) + 0.5, double(C.Y) + 0.5, double(C.Z) + 0.5);
	}

	// True if the position lies inside rock, blended between block centres.
	bool IsSolidAt(const FOSRMSVoxelWorld& World, const FVector& P)
	{
		const FVector Q = P - FVector(0.5, 0.5, 0.5);
		const int32 X = FMath::FloorToInt32(Q.X);
		const int32 Y = FMath::FloorToInt32(Q.Y);
		const int32 Z = FMath::FloorToInt32(Q.Z);
		const double Fx = Q.X - double(X);
		const double Fy = Q.Y - double(Y);
		const double Fz = Q.Z - double(Z);

		double Value = 0.0;
		for (int32 i = 0; i < 8; ++i)
		{
			const int32 Dx = i & 1;
			const int32 Dy = (i >> 1) & 1;
			const int32 Dz = (i >> 2) & 1;
			const double Weight = (Dx ? Fx : 1.0 - Fx) * (Dy ? Fy : 1.0 - Fy) * (Dz ? Fz : 1.0 - Fz);
			Value += Weight * World.GetSurfaceField(FOSRMSBlockCoord(X + Dx, Y + Dy, Z + Dz));
		}
		return Value >= 0.5;
	}

	bool FindNearestWalkable(FSolidCache& Cache, const FVector& P, FIntVector& OutCell)
	{
		const FIntVector Base(FMath::FloorToInt32(P.X), FMath::FloorToInt32(P.Y), FMath::FloorToInt32(P.Z));
		double Best = 1.0e30;
		for (int32 X = -NearestRadius; X <= NearestRadius; ++X)
		{
			for (int32 Y = -NearestRadius; Y <= NearestRadius; ++Y)
			{
				for (int32 Z = -NearestRadius; Z <= NearestRadius; ++Z)
				{
					const FIntVector C = Base + FIntVector(X, Y, Z);
					const double Distance = FVector::DistSquared(CellCentre(C), P);
					if (Distance < Best && Cache.IsWalkable(C))
					{
						Best = Distance;
						OutCell = C;
					}
				}
			}
		}
		return Best < 1.0e29;
	}
}

FOSRMSPathPoint OSRMSSurfacePath::SnapToSurface(const FOSRMSVoxelWorld& World, const FVector& Position)
{
	// The surface normal points away from the solid blocks around the position.
	const FIntVector Base(FMath::FloorToInt32(Position.X), FMath::FloorToInt32(Position.Y), FMath::FloorToInt32(Position.Z));
	FVector Away = FVector::ZeroVector;
	for (int32 X = -2; X <= 2; ++X)
	{
		for (int32 Y = -2; Y <= 2; ++Y)
		{
			for (int32 Z = -2; Z <= 2; ++Z)
			{
				const FIntVector C = Base + FIntVector(X, Y, Z);
				if (World.GetSurfaceField(FOSRMSBlockCoord(C.X, C.Y, C.Z)) >= 0.5)
				{
					const FVector Delta = CellCentre(C) - Position;
					const double DistSq = FMath::Max(Delta.SizeSquared(), 0.25);
					Away -= Delta / (DistSq * DistSq);
				}
			}
		}
	}

	FOSRMSPathPoint Point;
	Point.Position = Position;
	Point.Normal = Away.GetSafeNormal(UE_SMALL_NUMBER, Position.GetSafeNormal());

	// Look for the surface below the feet (or above, if the position is inside rock).
	constexpr double Step = 0.25;
	const bool bInside = IsSolidAt(World, Position);
	const FVector Direction = bInside ? Point.Normal : -Point.Normal;
	for (int32 i = 1; i <= 12; ++i)
	{
		if (IsSolidAt(World, Position + Direction * (Step * i)) != bInside)
		{
			double Near = Step * (i - 1);
			double Far = Step * i;
			for (int32 k = 0; k < 3; ++k)
			{
				const double Mid = (Near + Far) * 0.5;
				if (IsSolidAt(World, Position + Direction * Mid) != bInside)
				{
					Far = Mid;
				}
				else
				{
					Near = Mid;
				}
			}
			const FVector Surface = Position + Direction * ((Near + Far) * 0.5);
			Point.Position = Surface + Point.Normal * BodyHalfHeight;
			break;
		}
	}
	return Point;
}

void OSRMSSurfacePath::AddBlockedBox(const FOSRMSProtectedBox& Box)
{
	GBlockedBoxes.Add(Box);
}

void OSRMSSurfacePath::ClearBlockedBoxes()
{
	GBlockedBoxes.Reset();
}

bool OSRMSSurfacePath::FindPath(const FOSRMSVoxelWorld& World, const FVector& From, const FVector& To, TArray<FOSRMSPathPoint>& OutPath,
	const TArray<FVector>* Avoid)
{
	OutPath.Reset();
	FSolidCache Cache(World);
	FIntVector Start;
	FIntVector Goal;
	if (!FindNearestWalkable(Cache, From, Start) || !FindNearestWalkable(Cache, To, Goal))
	{
		return false;
	}

	struct FNode
	{
		FIntVector Cell;
		double Cost;
		int32 Parent;
		bool bClosed;
	};
	struct FOpen
	{
		double Estimate;
		int32 Node;
	};
	auto Cheaper = [](const FOpen& A, const FOpen& B) { return A.Estimate < B.Estimate; };
	auto Remaining = [&Goal](const FIntVector& C) { return FVector::Dist(CellCentre(C), CellCentre(Goal)) * 1.001; };

	TArray<FNode> Nodes;
	TMap<FIntVector, int32> Index;
	TArray<FOpen> Open;
	Nodes.Add({ Start, 0.0, INDEX_NONE, false });
	Index.Add(Start, 0);
	Open.HeapPush({ Remaining(Start), 0 }, Cheaper);

	int32 Expanded = 0;
	int32 Found = INDEX_NONE;
	while (Open.Num() > 0 && Expanded < MaxExpandedCells)
	{
		FOpen Top;
		Open.HeapPop(Top, Cheaper);
		if (Nodes[Top.Node].bClosed)
		{
			continue;
		}
		Nodes[Top.Node].bClosed = true;
		++Expanded;
		const FIntVector Cell = Nodes[Top.Node].Cell;
		const double Cost = Nodes[Top.Node].Cost;
		if (Cell == Goal)
		{
			Found = Top.Node;
			break;
		}

		for (int32 X = -1; X <= 1; ++X)
		{
			for (int32 Y = -1; Y <= 1; ++Y)
			{
				for (int32 Z = -1; Z <= 1; ++Z)
				{
					const int32 Axes = FMath::Abs(X) + FMath::Abs(Y) + FMath::Abs(Z);
					if (Axes == 0)
					{
						continue;
					}
					const FIntVector Next = Cell + FIntVector(X, Y, Z);
					if (!Cache.IsWalkable(Next))
					{
						continue;
					}
					// A diagonal step may not squeeze between two solid blocks.
					if (Axes > 1
						&& !(X != 0 && !Cache.IsSolid(Cell + FIntVector(X, 0, 0)))
						&& !(Y != 0 && !Cache.IsSolid(Cell + FIntVector(0, Y, 0)))
						&& !(Z != 0 && !Cache.IsSolid(Cell + FIntVector(0, 0, Z))))
					{
						continue;
					}

					double NextCost = Cost + FMath::Sqrt(double(Axes));
					if (Avoid)
					{
						for (const FVector& Other : *Avoid)
						{
							if (FVector::DistSquared(CellCentre(Next), Other) < AvoidRadius * AvoidRadius)
							{
								NextCost += AvoidCost / 3.0; // a robot covers about three cells of a route
								break;
							}
						}
					}
					if (const int32* Known = Index.Find(Next))
					{
						FNode& Node = Nodes[*Known];
						if (!Node.bClosed && NextCost < Node.Cost)
						{
							Node.Cost = NextCost;
							Node.Parent = Top.Node;
							Open.HeapPush({ NextCost + Remaining(Next), *Known }, Cheaper);
						}
					}
					else
					{
						const int32 NewNode = Nodes.Add({ Next, NextCost, Top.Node, false });
						Index.Add(Next, NewNode);
						Open.HeapPush({ NextCost + Remaining(Next), NewNode }, Cheaper);
					}
				}
			}
		}
	}

	if (Found == INDEX_NONE)
	{
		return false;
	}

	TArray<FVector> Points;
	for (int32 i = Found; i != INDEX_NONE; i = Nodes[i].Parent)
	{
		Points.Add(CellCentre(Nodes[i].Cell));
	}
	Algo::Reverse(Points);

	// Round off the zigzag of the block grid.
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		TArray<FVector> Smoothed = Points;
		for (int32 i = 1; i + 1 < Points.Num(); ++i)
		{
			Smoothed[i] = (Points[i - 1] + Points[i] * 2.0 + Points[i + 1]) * 0.25;
		}
		Points = MoveTemp(Smoothed);
	}

	OutPath.Reserve(Points.Num());
	for (const FVector& P : Points)
	{
		OutPath.Add(SnapToSurface(World, P));
	}
	return true;
}
