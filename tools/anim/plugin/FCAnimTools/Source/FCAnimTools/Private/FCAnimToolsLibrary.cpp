#include "FCAnimToolsLibrary.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/AnimInstance.h"
#include "Animation/Skeleton.h"
#include "AnimGraphNode_ComponentToLocalSpace.h"
#include "AnimGraphNode_LinkedInputPose.h"
#include "AnimGraphNode_LocalToComponentSpace.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_SequenceEvaluator.h"
#include "AnimGraphNode_TwoBoneIK.h"
#include "AnimGraphNode_TwoWayBlend.h"
#include "AnimGraphNode_IKRig.h"
#include "AnimGraphNode_ModifyBone.h"
#include "Engine/SkeletalMesh.h"
#include "Rig/IKRigDefinition.h"
#include "Rig/Solvers/IKRig_FBIKSolver.h"
#include "RigEditor/IKRigController.h"
#include "Factories/Factory.h"
#include "Animation/AnimSequenceBase.h"
#include "K2Node_VariableGet.h"
#include "AnimationGraphSchema.h"
#include "AssetToolsModule.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Factories/AnimBlueprintFactory.h"
#include "IAssetTools.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Modules/ModuleManager.h"

namespace
{
	template <class T>
	T* AddNode(UEdGraph& Graph, int32 X, int32 Y)
	{
		FGraphNodeCreator<T> Creator(Graph);
		T* Node = Creator.CreateNode();
		Node->NodePosX = X;
		Node->NodePosY = Y;
		Creator.Finalize();
		return Node;
	}

	UEdGraphPin* PosePin(UEdGraphNode* Node, EEdGraphPinDirection Direction)
	{
		for (UEdGraphPin* Pin : Node->Pins)
		{
			if (Pin->Direction == Direction && UAnimationGraphSchema::IsPosePin(Pin->PinType)) return Pin;
		}
		return nullptr;
	}

	UEdGraphPin* NamedPin(UEdGraphNode* Node, const TCHAR* Name, EEdGraphPinDirection Direction)
	{
		for (UEdGraphPin* Pin : Node->Pins)
		{
			if (Pin->Direction == Direction && Pin->PinName.ToString().Equals(Name, ESearchCase::IgnoreCase)) return Pin;
		}
		return nullptr;
	}

	// A float member variable read into a node's input pin
	bool Feed(UBlueprint* Blueprint, UEdGraph& Graph, FName Variable, UEdGraphNode* To, const TCHAR* PinName, int32 X, int32 Y,
		FString& Error)
	{
		FGraphNodeCreator<UK2Node_VariableGet> Creator(Graph);
		UK2Node_VariableGet* Get = Creator.CreateNode();
		Get->VariableReference.SetSelfMember(Variable);
		Get->NodePosX = X;
		Get->NodePosY = Y;
		Creator.Finalize();
		UEdGraphPin* Out = Get->FindPin(Variable, EGPD_Output);
		UEdGraphPin* In = NamedPin(To, PinName, EGPD_Input);
		if (!Out || !In || !Graph.GetSchema()->TryCreateConnection(Out, In))
		{
			Error = FString::Printf(TEXT("couldn't feed %s into %s.%s"), *Variable.ToString(), *To->GetName(), PinName);
			return false;
		}
		return true;
	}

	bool Link(UEdGraphNode* From, UEdGraphNode* To, FString& Error)
	{
		UEdGraphPin* Out = PosePin(From, EGPD_Output);
		UEdGraphPin* In = PosePin(To, EGPD_Input);
		if (!Out || !In)
		{
			Error = FString::Printf(TEXT("no pose pin to link %s -> %s"), *From->GetName(), *To->GetName());
			return false;
		}
		Out->MakeLinkTo(In);
		return true;
	}
}

UAnimBlueprint* UFCAnimToolsLibrary::BuildClimbIK(USkeleton* Skeleton, const FString& PackagePath, const FString& AssetName,
	const TArray<FName>& IKBones, UAnimSequenceBase* ClimbAnim, UAnimSequenceBase* ShimmyLeft,
	UAnimSequenceBase* ShimmyRight, UIKRigDefinition* LegRig, const TArray<FName>& PoseBones, FString& Error)
{
	if (!Skeleton) { Error = TEXT("no skeleton"); return nullptr; }
	TArray<FName> Wanted = IKBones;
	Wanted.Append(PoseBones);
	for (const FName& Bone : Wanted)
	{
		if (Skeleton->GetReferenceSkeleton().FindBoneIndex(Bone) == INDEX_NONE)
		{
			Error = FString::Printf(TEXT("skeleton has no bone %s"), *Bone.ToString());
			return nullptr;
		}
	}

	UAnimBlueprintFactory* Factory = NewObject<UAnimBlueprintFactory>();
	Factory->TargetSkeleton = Skeleton;
	Factory->ParentClass = UAnimInstance::StaticClass();
	Factory->BlueprintType = BPTYPE_Normal;
	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	UAnimBlueprint* Blueprint = Cast<UAnimBlueprint>(
		AssetTools.CreateAsset(AssetName, PackagePath, UAnimBlueprint::StaticClass(), Factory));
	if (!Blueprint) { Error = TEXT("couldn't create the animation blueprint"); return nullptr; }

	UEdGraph* AnimGraph = nullptr;
	for (UEdGraph* Graph : Blueprint->FunctionGraphs)
	{
		if (Graph && Graph->GetFName() == UEdGraphSchema_K2::GN_AnimGraph) AnimGraph = Graph;
	}
	if (!AnimGraph) { Error = TEXT("blueprint has no AnimGraph"); return nullptr; }
	UAnimGraphNode_Root* Root = nullptr;
	for (UEdGraphNode* Node : AnimGraph->Nodes)
	{
		if (UAnimGraphNode_Root* R = Cast<UAnimGraphNode_Root>(Node)) Root = R;
	}
	if (!Root) { Error = TEXT("AnimGraph has no output pose node"); return nullptr; }

	// Input Pose (the main animation's result) [blended with the climbing animation] -> component space -> IK chain
	// -> local space -> Output Pose
	UEdGraphNode* Previous = AddNode<UAnimGraphNode_LinkedInputPose>(*AnimGraph, -1800, 0);
	if (ClimbAnim)
	{
		FEdGraphPinType Float(UEdGraphSchema_K2::PC_Real, UEdGraphSchema_K2::PC_Float, nullptr, EPinContainerType::None,
			false, FEdGraphTerminalType());
		for (const TCHAR* V : {TEXT("ClimbTime"), TEXT("ClimbWeight"), TEXT("SideTime"), TEXT("SideWeight"), TEXT("SideDir")})
			FBlueprintEditorUtils::AddMemberVariable(Blueprint, V, Float);

		FObjectPropertyBase* SeqProp = FindFProperty<FObjectPropertyBase>(FAnimNode_SequenceEvaluator::StaticStruct(), TEXT("Sequence"));
		if (!SeqProp) { Error = TEXT("no Sequence property on the sequence evaluator"); return nullptr; }
		// An evaluator for Anim at the time in variable TimeVar
		auto Evaluate = [&](UAnimSequenceBase* Anim, const TCHAR* TimeVar, int32 Y) -> UEdGraphNode*
		{
			UAnimGraphNode_SequenceEvaluator* Eval = AddNode<UAnimGraphNode_SequenceEvaluator>(*AnimGraph, -2400, Y);
			SeqProp->SetObjectPropertyValue_InContainer(&Eval->Node, Anim);
			Eval->ReconstructNode();
			if (!Feed(Blueprint, *AnimGraph, TimeVar, Eval, TEXT("ExplicitTime"), -2650, Y + 50, Error)) return nullptr;
			return Eval;
		};
		// A two-way blend of PoseA and PoseB by variable AlphaVar
		auto Mix = [&](UEdGraphNode* PoseA, UEdGraphNode* PoseB, const TCHAR* AlphaVar, int32 X, int32 Y) -> UEdGraphNode*
		{
			UAnimGraphNode_TwoWayBlend* Blend = AddNode<UAnimGraphNode_TwoWayBlend>(*AnimGraph, X, Y);
			UEdGraphPin* A = NamedPin(Blend, TEXT("A"), EGPD_Input);
			UEdGraphPin* B = NamedPin(Blend, TEXT("B"), EGPD_Input);
			UEdGraphPin* OutA = PosePin(PoseA, EGPD_Output);
			UEdGraphPin* OutB = PosePin(PoseB, EGPD_Output);
			if (!A || !B || !OutA || !OutB) { Error = TEXT("blend pins not found"); return nullptr; }
			OutA->MakeLinkTo(A);
			OutB->MakeLinkTo(B);
			if (!Feed(Blueprint, *AnimGraph, AlphaVar, Blend, TEXT("Alpha"), X - 250, Y + 150, Error)) return nullptr;
			return Blend;
		};
		// Input Pose x (climb loop x (shimmy left x shimmy right by SideDir) by SideWeight) by ClimbWeight
		UEdGraphNode* Climb = Evaluate(ClimbAnim, TEXT("ClimbTime"), 250);
		if (!Climb) return nullptr;
		if (ShimmyLeft && ShimmyRight)
		{
			UEdGraphNode* Left = Evaluate(ShimmyLeft, TEXT("SideTime"), 500);
			UEdGraphNode* Right = Evaluate(ShimmyRight, TEXT("SideTime"), 750);
			UEdGraphNode* Side = Left && Right ? Mix(Left, Right, TEXT("SideDir"), -2100, 600) : nullptr;
			Climb = Side ? Mix(Climb, Side, TEXT("SideWeight"), -1800, 350) : nullptr;
			if (!Climb) return nullptr;
		}
		Previous = Mix(Previous, Climb, TEXT("ClimbWeight"), -1500, 0);
		if (!Previous) return nullptr;
	}
	if (LegRig)
	{
		UAnimGraphNode_IKRig* Rig = AddNode<UAnimGraphNode_IKRig>(*AnimGraph, -1350, -250);
		// the node struct is private: reach it through reflection
		FStructProperty* NodeProp = FindFProperty<FStructProperty>(UAnimGraphNode_IKRig::StaticClass(), TEXT("Node"));
		if (!NodeProp) { Error = TEXT("no Node on the IK Rig graph node"); return nullptr; }
		FAnimNode_IKRig& RigNode = *NodeProp->ContainerPtrToValuePtr<FAnimNode_IKRig>(Rig);
		RigNode.RigDefinitionAsset = LegRig;
		RigNode.Goals.Reset();
		for (const UIKRigEffectorGoal* G : LegRig->GetGoalArray())
		{
			FIKRigGoal& Goal = RigNode.Goals.Emplace_GetRef(G->GoalName);
			Goal.TransformSource = EIKRigGoalTransformSource::Manual;
			Goal.PositionAlpha = 0.f;     // off until FreeClimb drives it
			Goal.RotationAlpha = 0.f;
			Goal.PositionSpace = EIKRigGoalSpace::World;
			Goal.RotationSpace = EIKRigGoalSpace::Additive;
		}
		RigNode.Alpha = 1.f;
		Rig->ReconstructNode();
		if (!Link(Previous, Rig, Error)) return nullptr;
		Previous = Rig;
	}
	UEdGraphNode* ToComponent = AddNode<UAnimGraphNode_LocalToComponentSpace>(*AnimGraph, -1200, 0);
	if (!Link(Previous, ToComponent, Error)) return nullptr;
	Previous = ToComponent;
	int32 X = -1000;
	for (const FName& Bone : IKBones)
	{
		UAnimGraphNode_TwoBoneIK* IK = AddNode<UAnimGraphNode_TwoBoneIK>(*AnimGraph, X, 0);
		X += 250;
		FAnimNode_TwoBoneIK& N = IK->Node;
		N.IKBone.BoneName = Bone;
		N.EffectorLocationSpace = BCS_WorldSpace;
		N.JointTargetLocationSpace = BCS_WorldSpace;
		N.EffectorLocation = FVector::ZeroVector;
		N.JointTargetLocation = FVector::ZeroVector;
		N.bAllowStretching = false;
		N.bAllowTwist = true;
		N.Alpha = 0.f;   // off until FreeClimb drives it
		// Hide the value pins: the node then reads its own struct, which FreeClimb writes at runtime.
		for (FOptionalPinFromProperty& Pin : IK->ShowPinForProperties)
		{
			const FName P = Pin.PropertyName;
			if (P == TEXT("Alpha") || P == TEXT("EffectorLocation") || P == TEXT("JointTargetLocation") ||
				P == TEXT("bAlphaBoolEnabled") || P == TEXT("AlphaCurveName"))
			{
				Pin.bShowPin = false;
			}
		}
		IK->ReconstructNode();
		IK->Node.Alpha = 0.f;   // reconstructing can restore the struct's default (1)
		if (!Link(Previous, IK, Error)) return nullptr;
		Previous = IK;
	}
	// Hold-based climbing: FreeClimb poses these bones itself (parents first), in component space. Same as above: no
	// value pins, alpha 0, the mod writes the node structs. Translation is set on the bones the mod places (the pelvis
	// and the shoulders); the others only turn.
	for (const FName& Bone : PoseBones)
	{
		UAnimGraphNode_ModifyBone* Pose = AddNode<UAnimGraphNode_ModifyBone>(*AnimGraph, X, 0);
		X += 250;
		auto Setup = [&]()
		{
			FAnimNode_ModifyBone& N = Pose->Node;
			const FString Name = Bone.ToString().ToLower();
			N.BoneToModify.BoneName = Bone;
			N.TranslationMode = Name == TEXT("pelvis") || Name.StartsWith(TEXT("upperarm_")) ? BMM_Replace : BMM_Ignore;
			N.RotationMode = BMM_Replace;
			N.ScaleMode = BMM_Ignore;
			N.TranslationSpace = N.RotationSpace = BCS_ComponentSpace;
			N.Alpha = 0.f;
		};
		Setup();
		for (FOptionalPinFromProperty& Pin : Pose->ShowPinForProperties) Pin.bShowPin = false;
		Pose->ReconstructNode();
		Setup();
		if (!Link(Previous, Pose, Error)) return nullptr;
		Previous = Pose;
	}
	UEdGraphNode* ToLocal = AddNode<UAnimGraphNode_ComponentToLocalSpace>(*AnimGraph, X, 0);
	if (!Link(Previous, ToLocal, Error)) return nullptr;
	if (!Link(ToLocal, Root, Error)) return nullptr;

	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	if (Blueprint->Status == BS_Error)
	{
		Error = TEXT("animation blueprint failed to compile (see the log)");
		return nullptr;
	}
	return Blueprint;
}

namespace
{
	FName FindBone(const FReferenceSkeleton& Ref, const TCHAR* Name)
	{
		for (int32 i = 0; i < Ref.GetNum(); ++i)
		{
			if (Ref.GetBoneName(i).ToString().Equals(Name, ESearchCase::IgnoreCase)) return Ref.GetBoneName(i);
		}
		return NAME_None;
	}
}

UIKRigDefinition* UFCAnimToolsLibrary::BuildLegRig(USkeletalMesh* Mesh, const FString& PackagePath,
	const FString& AssetName, float KneeMin, float KneeMax, FString& Error)
{
	if (!Mesh) { Error = TEXT("no mesh"); return nullptr; }
	const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
	const FName Pelvis = FindBone(Ref, TEXT("pelvis"));
	const FName Feet[2] = { FindBone(Ref, TEXT("foot_l")), FindBone(Ref, TEXT("foot_r")) };
	const FName Calves[2] = { FindBone(Ref, TEXT("calf_l")), FindBone(Ref, TEXT("calf_r")) };
	if (Pelvis.IsNone() || Feet[0].IsNone() || Feet[1].IsNone() || Calves[0].IsNone() || Calves[1].IsNone())
	{
		Error = TEXT("pelvis / calf / foot bones not found");
		return nullptr;
	}

	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	UIKRigDefinition* Rig = Cast<UIKRigDefinition>(AssetTools.CreateAsset(AssetName, PackagePath,
		UIKRigDefinition::StaticClass(), nullptr));
	if (!Rig) { Error = TEXT("couldn't create the IK rig"); return nullptr; }
	UIKRigController* C = UIKRigController::GetController(Rig);
	if (!C->SetSkeletalMesh(Mesh)) { Error = TEXT("the IK rig refused the mesh"); return nullptr; }

	const int32 S = C->AddSolver(UIKRigFBIKSolver::StaticClass());
	UIKRigFBIKSolver* Solver = Cast<UIKRigFBIKSolver>(C->GetSolverAtIndex(S));
	if (!Solver) { Error = TEXT("couldn't add the full-body solver"); return nullptr; }
	C->SetRootBone(Pelvis, S);
	Solver->RootBehavior = EPBIKRootBehavior::PinToInput;   // the body stays where the animation has it
	Solver->Iterations = 30;
	Solver->bAllowStretch = false;

	const TCHAR* GoalNames[2] = { TEXT("FC_foot_l"), TEXT("FC_foot_r") };
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const FName Goal = C->AddNewGoal(GoalNames[Side], Feet[Side]);
		if (Goal.IsNone() || !C->ConnectGoalToSolver(Goal, S)) { Error = TEXT("couldn't add a foot goal"); return nullptr; }
		if (UIKRig_FBIKEffector* E = Cast<UIKRig_FBIKEffector>(C->GetGoalSettingsForSolver(Goal, S)))
		{
			E->PullChainAlpha = 0.f;   // the foot pulls its own leg, not the pelvis
			E->PinRotation = 0.f;      // the foot turns with the shin (the ankle settings below keep its angle)
		}
		// Ankle: within a little of its animated angle to the shin, so the foot follows the leg
		if (!C->AddBoneSetting(Feet[Side], S)) { Error = TEXT("couldn't add the ankle settings"); return nullptr; }
		if (UIKRig_FBIKBoneSettings* A = Cast<UIKRig_FBIKBoneSettings>(C->GetBoneSettings(Feet[Side], S)))
		{
			A->X = A->Y = A->Z = EPBIKLimitType::Limited;
			A->MinX = A->MinY = A->MinZ = -20.f;
			A->MaxX = A->MaxY = A->MaxZ = 20.f;
		}

		// Knee: a hinge about the calf's local Z (twist and sideways bend locked), within KneeMin..KneeMax of the
		// animated pose, preferring to bend forward when the leg is squashed
		if (!C->AddBoneSetting(Calves[Side], S)) { Error = TEXT("couldn't add the knee settings"); return nullptr; }
		UIKRig_FBIKBoneSettings* K = Cast<UIKRig_FBIKBoneSettings>(C->GetBoneSettings(Calves[Side], S));
		if (!K) { Error = TEXT("no knee settings"); return nullptr; }
		K->X = EPBIKLimitType::Locked;
		K->Y = EPBIKLimitType::Locked;
		K->Z = EPBIKLimitType::Limited;
		K->MinZ = KneeMin;
		K->MaxZ = KneeMax;
		K->bUsePreferredAngles = true;
		K->PreferredAngles = FVector(0, 0, 45);
	}
	Rig->MarkPackageDirty();
	return Rig;
}
