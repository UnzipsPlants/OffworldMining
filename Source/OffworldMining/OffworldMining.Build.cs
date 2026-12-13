// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class OffworldMining : ModuleRules
{
    public OffworldMining(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "ProceduralMeshComponent", "Slate", "SlateCore" });

        PrivateDependencyModuleNames.AddRange(new string[] { });

        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.Add("UnrealEd");
        }

        // Make every feature subfolder searchable, so headers can be included by file name only.
        PrivateIncludePaths.Add(ModuleDirectory);
        foreach (string Directory in System.IO.Directory.GetDirectories(ModuleDirectory, "*", SearchOption.AllDirectories))
        {
            PrivateIncludePaths.Add(Directory);
        }
    }
}