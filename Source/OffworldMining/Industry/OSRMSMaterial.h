#pragma once

#include "CoreMinimal.h"
#include "UObject/Class.h"
#include "OSRMSVoxelWorld.h"
#include "OSRMSMaterial.generated.h"

// Everything that can be stored or processed. The first nine entries must match EOSRMSResource.
UENUM(BlueprintType)
enum class EOSRMSMaterial : uint8
{
	Rock = 0,
	IronOre = 1,
	Carbon = 2,
	CopperOre = 3,
	Uranium = 4,
	SilicateRock = 5,
	NickelMaterial = 6,
	TitaniumMinerals = 7,
	HydratedMinerals = 8,
	StoneComposite = 9,
	Steel = 10,
	Copper = 11
};

#define OSRMS_CHECK_MATERIAL(Name) static_assert(int32(EOSRMSMaterial::Name) == int32(EOSRMSResource::Name), "Material order differs from EOSRMSResource: " #Name);
OSRMS_CHECK_MATERIAL(Rock)
OSRMS_CHECK_MATERIAL(IronOre)
OSRMS_CHECK_MATERIAL(Carbon)
OSRMS_CHECK_MATERIAL(CopperOre)
OSRMS_CHECK_MATERIAL(Uranium)
OSRMS_CHECK_MATERIAL(SilicateRock)
OSRMS_CHECK_MATERIAL(NickelMaterial)
OSRMS_CHECK_MATERIAL(TitaniumMinerals)
OSRMS_CHECK_MATERIAL(HydratedMinerals)
#undef OSRMS_CHECK_MATERIAL
static_assert(int32(EOSRMSMaterial::StoneComposite) == OSRMSVoxelConstants::ResourceCount, "Raw material count changed.");

FORCEINLINE bool OSRMSIsRawMaterial(EOSRMSMaterial Material)
{
	return int32(Material) < OSRMSVoxelConstants::ResourceCount;
}

FORCEINLINE FString OSRMSMaterialToString(EOSRMSMaterial Material)
{
	const UEnum* Enum = StaticEnum<EOSRMSMaterial>();
	return Enum ? Enum->GetNameStringByValue(int64(Material)) : FString(TEXT("?"));
}