#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "FCAnimToolsLibrary.generated.h"

class UAnimBlueprint;
class UAnimSequenceBase;
class USkeleton;
class USkeletalMesh;
class UIKRigDefinition;

UCLASS()
class FCANIMTOOLS_API UFCAnimToolsLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	/** Build a post-process animation blueprint for Skeleton at PackagePath/AssetName:
	 *  Input Pose blended (variable ClimbWeight) with ClimbAnim at variable ClimbTime (seconds), itself blended
	 *  (SideWeight) with ShimmyLeft / ShimmyRight (SideDir 0 / 1) at SideTime when both are given; then one
	 *  Two Bone IK per bone in IKBones (world-space effector and joint target, alpha 0) -> Output Pose.
	 *  The effector, joint target and alpha pins are hidden, so FreeClimb drives them by writing the node structs.
	 *  With LegRig, an IK Rig node running it sits before the Two Bone IK chain (its goals start off). 
	 *  Last, one Transform Bone per bone in PoseBones (component space, alpha 0), for the hold-based climbing, which
	 *  poses the whole body itself. ClimbAnim, the shimmies, LegRig and IKBones may be left out.
	 *  Returns the compiled blueprint, or null with Error set. The caller saves it. */
	UFUNCTION(BlueprintCallable, Category = "FreeClimb")
	static UAnimBlueprint* BuildClimbIK(USkeleton* Skeleton, const FString& PackagePath, const FString& AssetName,
		const TArray<FName>& IKBones, UAnimSequenceBase* ClimbAnim, UAnimSequenceBase* ShimmyLeft,
		UAnimSequenceBase* ShimmyRight, UIKRigDefinition* LegRig, const TArray<FName>& PoseBones, FString& Error);

	/** Build a full-body IK rig for the legs of Mesh at PackagePath/AssetName: root the pelvis (pinned to the input
	 *  pose), goals foot_l / foot_r (named FC_foot_l / FC_foot_r, not exposed as pins: FreeClimb writes the node's
	 *  goals), knees as one-way hinges about their local Z axis (KneeMin..KneeMax degrees of change from the
	 *  animated pose; positive bends the knee further). Returns the rig, or null with Error set. The caller saves it. */
	UFUNCTION(BlueprintCallable, Category = "FreeClimb")
	static UIKRigDefinition* BuildLegRig(USkeletalMesh* Mesh, const FString& PackagePath, const FString& AssetName,
		float KneeMin, float KneeMax, FString& Error);
};
