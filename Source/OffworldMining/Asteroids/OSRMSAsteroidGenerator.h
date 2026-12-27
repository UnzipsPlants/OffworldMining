#pragma once

#include "CoreMinimal.h"
#include "OSRMSAsteroidTypes.h"

class UOSRMSAsteroidFieldSettings;

// Deterministic generator. The same settings and the same cell always give the same asteroids.
class FOSRMSAsteroidGenerator
{
public:
	// 64-bit ID: 18 bits per cell axis and 8 bits for the index in the cell.
	static int64 MakeId(const FIntVector& Cell, int32 Index);

	static void GenerateCell(const UOSRMSAsteroidFieldSettings& Settings, const FIntVector& Cell, TArray<FOSRMSAsteroidInfo>& Out);

	static void GenerateBlock(const UOSRMSAsteroidFieldSettings& Settings, const FIntVector& MinCell, const FIntVector& MaxCell, TArray<FOSRMSAsteroidInfo>& Out);

	// Asteroids whose surface lies within RangeMeters of CentreMeters.
	static void GenerateInRange(const UOSRMSAsteroidFieldSettings& Settings, const FVector& CentreMeters, double RangeMeters, TArray<FOSRMSAsteroidInfo>& Out);

	static FOSRMSBlockComposition MakeComposition(EOSRMSAsteroidClass Class, int32 MainPercent);
};