#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "AsteroidSeedTest.generated.h"

class UAsteroidDefinition;

// Temporary test actor. Checks that the seed gives repeatable numbers. Not part of the game.
UCLASS()
class OFFWORLDMINING_API AAsteroidSeedTest : public AActor
{
	GENERATED_BODY()

public:
	AAsteroidSeedTest();

	UPROPERTY(EditAnywhere, Category = "Seed")
	TObjectPtr<UAsteroidDefinition> Definition;

	UPROPERTY(EditAnywhere, Category = "Seed")
	FIntVector TestChunk = FIntVector(0, 3, 5);

protected:
	virtual void BeginPlay() override;
};