// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

// Automated tests. Built with the editor only, so nothing here can end up in a package.
// Run them in the editor under Tools > Session Frontend > Automation, filter "Finals".
// Folders and test names follow FinalsGame's folders: Finals.Camera.* is in Camera. Support is shared.
public class FinalsTests : ModuleRules
{
	public FinalsTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateIncludePaths.Add(ModuleDirectory);

		PrivateDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "FinalsGame",
			"CQTest", "EngineSettings", "LevelEditor", "UnrealEd", "UMG", "Slate", "SlateCore"
		});

		SetupIrisSupport(Target);
	}
}
