// Runtime rig correction and anatomical ragdoll limits for War Mode people.
// Non-destructive: nothing under Content is modified. The live pose is corrected after the animation is evaluated
// (knees / elbows that bend the wrong way, legs that swing sideways, arms raised overhead by a bad generated clip),
// and ragdoll constraints get anatomical limits when the ragdoll starts.
#include "FpvWarDirector.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimSequence.h"
#include "ReferenceSkeleton.h"
#include "PhysicsEngine/ConstraintInstance.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Components/SkinnedMeshComponent.h"

namespace FpvRig
{
	enum ERole : uint8
	{
		R_Hips, R_Spine, R_Head,
		R_ThighL, R_ShinL, R_FootL, R_ToeL,
		R_ThighR, R_ShinR, R_FootR, R_ToeR,
		R_UArmL, R_FArmL, R_HandL,
		R_UArmR, R_FArmR, R_HandR,
		R_Count
	};

	static bool SideOk(const FString& L, int32 Side)
	{
		const bool bLeft = L.Contains(TEXT("left")) || L.Contains(TEXT("_l_")) || L.Contains(TEXT("-l-")) || L.EndsWith(TEXT("_l")) || L.Contains(TEXT(".l")) || L.StartsWith(TEXT("l_"));
		const bool bRight = L.Contains(TEXT("right")) || L.Contains(TEXT("_r_")) || L.Contains(TEXT("-r-")) || L.EndsWith(TEXT("_r")) || L.Contains(TEXT(".r")) || L.StartsWith(TEXT("r_"));
		if (Side < 0) return bLeft && !bRight;
		if (Side > 0) return bRight && !bLeft;
		return true;
	}

	static bool Any(const FString& L, std::initializer_list<const TCHAR*> Keys)
	{
		for (const TCHAR* K : Keys)
		{
			if (L.Contains(K)) return true;
		}
		return false;
	}

	static bool Ignored(const FString& L)
	{
		return Any(L, { TEXT("twist"), TEXT("coat"), TEXT("skirt"), TEXT("adj"), TEXT("nub"), TEXT("_end"), TEXT("hair"), TEXT("bust"), TEXT("obi"), TEXT("sleeve") });
	}

	/** Bone index for a role: first bone (in skeleton order) matching the side and one of the include tokens. */
	static int32 FindRole(const FReferenceSkeleton& RS, int32 Side, std::initializer_list<const TCHAR*> Inc, std::initializer_list<const TCHAR*> Exc)
	{
		for (int32 i = 0; i < RS.GetNum(); ++i)
		{
			const FString L = RS.GetBoneName(i).ToString().ToLower();
			if (Ignored(L) || !SideOk(L, Side) || !Any(L, Inc) || Any(L, Exc))
			{
				continue;
			}
			return i;
		}
		return INDEX_NONE;
	}

	static void ResolveRoles(const FReferenceSkeleton& RS, int32* Out)
	{
		for (int32 i = 0; i < R_Count; ++i) Out[i] = INDEX_NONE;
		Out[R_Hips] = FindRole(RS, 0, { TEXT("hips"), TEXT("pelvis") }, {});
		Out[R_Head] = FindRole(RS, 0, { TEXT("head") }, { TEXT("top"), TEXT("eye") });
		for (int32 S = 0; S < 2; ++S)
		{
			const int32 Side = S == 0 ? -1 : 1;
			const int32 O = S * 4;
			const int32 A = S * 3;
			int32 Thigh = FindRole(RS, Side, { TEXT("upleg"), TEXT("upperleg"), TEXT("upper_leg"), TEXT("thigh") }, {});
			int32 Shin = FindRole(RS, Side, { TEXT("lowerleg"), TEXT("lower_leg"), TEXT("calf"), TEXT("shin") }, {});
			if (Thigh == INDEX_NONE)
			{
				// Gojo-style: "Left-leg" is the thigh, "Left-knee" the shin.
				Thigh = FindRole(RS, Side, { TEXT("leg") }, { TEXT("lower"), TEXT("knee") });
			}
			if (Shin == INDEX_NONE)
			{
				Shin = FindRole(RS, Side, { TEXT("knee") }, {});
			}
			if (Shin == INDEX_NONE)
			{
				// Mixamo: "LeftLeg" is the shin.
				Shin = FindRole(RS, Side, { TEXT("leg") }, { TEXT("upleg") });
			}
			Out[R_ThighL + O] = Thigh;
			Out[R_ShinL + O] = Shin;
			Out[R_FootL + O] = FindRole(RS, Side, { TEXT("foot"), TEXT("ankle") }, {});
			Out[R_ToeL + O] = FindRole(RS, Side, { TEXT("toe") }, {});
			int32 U = FindRole(RS, Side, { TEXT("upperarm"), TEXT("upper_arm"), TEXT("arm_stretch"), TEXT("uarm") }, {});
			if (U == INDEX_NONE)
			{
				U = FindRole(RS, Side, { TEXT("arm") }, { TEXT("fore"), TEXT("lower"), TEXT("shoulder") });
			}
			Out[R_UArmL + A] = U;
			Out[R_FArmL + A] = FindRole(RS, Side, { TEXT("lowerarm"), TEXT("lower_arm"), TEXT("forearm"), TEXT("elbow"), TEXT("larm") }, {});
			Out[R_HandL + A] = FindRole(RS, Side, { TEXT("hand"), TEXT("wrist") }, { TEXT("thumb"), TEXT("index"), TEXT("middle"), TEXT("ring"), TEXT("pinky") });
		}
	}

	static void RefComponentSpace(const FReferenceSkeleton& RS, TArray<FTransform>& Out)
	{
		const TArray<FTransform>& Local = RS.GetRefBonePose();
		Out.SetNum(RS.GetNum());
		for (int32 i = 0; i < RS.GetNum(); ++i)
		{
			const int32 P = RS.GetParentIndex(i);
			Out[i] = P >= 0 ? Local[i] * Out[P] : Local[i];
		}
	}

	/** Rotate Bone and everything below it about Pivot by Q (component space). */
	static void RotateSubtree(TArray<FTransform>& CS, const FReferenceSkeleton& RS, int32 Bone, const FVector& Pivot, const FQuat& Q)
	{
		if (Bone == INDEX_NONE || Q.IsIdentity(1.0e-6f))
		{
			return;
		}
		for (int32 i = Bone; i < CS.Num(); ++i)
		{
			if (i != Bone && !RS.BoneIsChildOf(i, Bone))
			{
				continue;
			}
			CS[i].SetLocation(Pivot + Q.RotateVector(CS[i].GetLocation() - Pivot));
			CS[i].SetRotation((Q * CS[i].GetRotation()).GetNormalized());
		}
	}

	static double SignedAngle(const FVector& From, const FVector& To, const FVector& Axis)
	{
		const FVector A = FVector::VectorPlaneProject(From, Axis).GetSafeNormal();
		const FVector B = FVector::VectorPlaneProject(To, Axis).GetSafeNormal();
		if (A.IsNearlyZero() || B.IsNearlyZero())
		{
			return 0.0;
		}
		return FMath::Atan2(FVector::DotProduct(FVector::CrossProduct(A, B), Axis), FVector::DotProduct(A, B));
	}
}

struct FFpvRigFixState
{
	int32 Role[FpvRig::R_Count];
	FVector Fwd = FVector::YAxisVector;
	FVector Lat = FVector::XAxisVector;   // character's left
	bool bValid = false;
	bool bLegsLateral = false;
	bool bArmsUpL = false, bArmsUpR = false;
	TArray<FTransform> RefCS;
	TWeakObjectPtr<USkeletalMesh> Mesh;
	// stats (audit)
	int32 Frames = 0, KneeFixed = 0, ElbowFixed = 0, LegRemap = 0, ArmFixed = 0;
};

static TMap<TWeakObjectPtr<USkeletalMeshComponent>, TSharedPtr<FFpvRigFixState>> GRigStates;
static TMap<TWeakObjectPtr<USkeletalMeshComponent>, FDelegateHandle> GRigHandles;

static bool RigFixDisabled()
{
	static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("FpvNoRigFix"));
	return bOff;
}

using namespace FpvRig;

/** Sample a clip: component-space positions per sampled frame. */
static void SampleClip(const UAnimSequence* Seq, const FReferenceSkeleton& RS, int32 Samples, TArray<TArray<FVector>>& Out)
{
	Out.Reset();
	if (!Seq || Seq->GetPlayLength() <= 0.0f)
	{
		return;
	}
	const TArray<FTransform>& RefLocal = RS.GetRefBonePose();
	for (int32 s = 0; s < Samples; ++s)
	{
		const double T = Seq->GetPlayLength() * s / Samples;
		TArray<FTransform> Local = RefLocal;
		for (int32 b = 0; b < RS.GetNum(); ++b)
		{
			Seq->GetBoneTransform(Local[b], FSkeletonPoseBoneIndex(b), FAnimExtractContext(T), false);
		}
		TArray<FVector> CS;
		TArray<FTransform> CT;
		CT.SetNum(RS.GetNum());
		CS.SetNum(RS.GetNum());
		for (int32 b = 0; b < RS.GetNum(); ++b)
		{
			const int32 P = RS.GetParentIndex(b);
			CT[b] = P >= 0 ? Local[b] * CT[P] : Local[b];
			CS[b] = CT[b].GetLocation();
		}
		Out.Add(MoveTemp(CS));
	}
}

static TSharedPtr<FFpvRigFixState> BuildState(USkeletalMeshComponent* Skel, UAnimSequence* Run, UAnimSequence* Walk, UAnimSequence* Idle)
{
	TSharedPtr<FFpvRigFixState> St = MakeShared<FFpvRigFixState>();
	USkeletalMesh* Mesh = Skel ? Skel->GetSkeletalMeshAsset() : nullptr;
	if (!Mesh)
	{
		return St;
	}
	St->Mesh = Mesh;
	const FReferenceSkeleton& RS = Mesh->GetRefSkeleton();
	ResolveRoles(RS, St->Role);
	RefComponentSpace(RS, St->RefCS);
	const int32* R = St->Role;
	if (R[R_ThighL] == INDEX_NONE || R[R_ShinL] == INDEX_NONE || R[R_FootL] == INDEX_NONE || R[R_ThighR] == INDEX_NONE || R[R_ShinR] == INDEX_NONE || R[R_FootR] == INDEX_NONE)
	{
		return St;
	}
	auto RP = [&](int32 Role) { return R[Role] != INDEX_NONE ? St->RefCS[R[Role]].GetLocation() : FVector::ZeroVector; };
	FVector F = FVector::ZeroVector;
	for (int32 S = 0; S < 2; ++S)
	{
		const int32 O = S * 4;
		if (R[R_ToeL + O] != INDEX_NONE)
		{
			F += RP(R_ToeL + O) - RP(R_FootL + O);
		}
	}
	F.Z = 0.0;
	if (!F.Normalize())
	{
		F = FVector::YAxisVector;
	}
	St->Fwd = F;
	// left = up x forward? up(Z) x fwd(Y) = -X ... character left is +X when facing +Y: Left = Fwd x Up
	St->Lat = FVector::CrossProduct(F, FVector::UpVector).GetSafeNormal();
	St->bValid = true;

	// Classify the clips: leg swing plane and raised arms.
	const double LegLen = FMath::Max(10.0, (RP(R_ThighL) - RP(R_FootL)).Size());
	double LatAmp = 0.0, FwdAmp = 0.0;
	int32 UpL = 0, UpR = 0, ArmFrames = 0;
	for (UAnimSequence* Seq : { Run, Walk })
	{
		TArray<TArray<FVector>> Frames;
		SampleClip(Seq, RS, 16, Frames);
		for (const TArray<FVector>& P : Frames)
		{
			for (int32 S = 0; S < 2; ++S)
			{
				const int32 O = S * 4;
				const FVector V = P[R[R_ShinL + O]] - P[R[R_ThighL + O]];
				const FVector V0 = RP(R_ShinL + O) - RP(R_ThighL + O);
				LatAmp = FMath::Max(LatAmp, FMath::Abs(FVector::DotProduct(V - V0, St->Lat)));
				FwdAmp = FMath::Max(FwdAmp, FMath::Abs(FVector::DotProduct(V - V0, St->Fwd)));
			}
		}
	}
	St->bLegsLateral = LatAmp > 0.18 * LegLen && LatAmp > 1.4 * FwdAmp;
	for (UAnimSequence* Seq : { Run, Walk, Idle })
	{
		TArray<TArray<FVector>> Frames;
		SampleClip(Seq, RS, 12, Frames);
		for (const TArray<FVector>& P : Frames)
		{
			++ArmFrames;
			for (int32 S = 0; S < 2; ++S)
			{
				const int32 A = S * 3;
				if (R[R_UArmL + A] == INDEX_NONE || R[R_FArmL + A] == INDEX_NONE) continue;
				const FVector U = (P[R[R_FArmL + A]] - P[R[R_UArmL + A]]).GetSafeNormal();
				if (U.Z > 0.2)
				{
					if (S == 0) ++UpL; else ++UpR;
				}
			}
		}
	}
	St->bArmsUpL = ArmFrames > 0 && UpL * 3 > ArmFrames;
	St->bArmsUpR = ArmFrames > 0 && UpR * 3 > ArmFrames;
	return St;
}

/** Correct one evaluated component-space pose in place. */
static void CorrectPose(FFpvRigFixState& St, const FReferenceSkeleton& RS, TArray<FTransform>& CS)
{
	const int32* R = St.Role;
	const FVector Up = FVector::UpVector;
	auto Pos = [&](int32 Role) { return CS[R[Role]].GetLocation(); };
	++St.Frames;

	for (int32 S = 0; S < 2; ++S)
	{
		const int32 O = S * 4;
		const int32 Thigh = R[R_ThighL + O], Shin = R[R_ShinL + O], Foot = R[R_FootL + O];
		if (Thigh == INDEX_NONE || Shin == INDEX_NONE || Foot == INDEX_NONE || Foot >= CS.Num()) continue;
		const double SideSign = S == 0 ? 1.0 : -1.0;   // left leg swings toward the character's left

		// Legs that swing sideways instead of forward/back: turn the swing into the sagittal plane.
		if (St.bLegsLateral)
		{
			const FVector Hip = Pos(R_ThighL + O);
			const FVector Knee = Pos(R_ShinL + O);
			const FVector K0 = St.RefCS[Shin].GetLocation() - St.RefCS[Thigh].GetLocation();
			const FVector K = Knee - Hip;
			const double LatOff = FVector::DotProduct(K - K0, St.Lat) * SideSign;   // + = swung outward to this leg's side
			const double Ang = SignedAngle(-Up, K, -St.Lat);                          // current forward swing of the thigh
			const double Target = FMath::Atan2(LatOff, FMath::Max(1.0, K.Size()));    // lateral offset -> forward angle
			const double Delta = FMath::Clamp(Target - Ang, -1.2, 1.2);
			if (FMath::Abs(Delta) > 0.01)
			{
				RotateSubtree(CS, RS, Thigh, Hip, FQuat(-St.Lat, Delta));
				++St.LegRemap;
			}
		}

		// Knee: the shin may only fold backward (heel toward the hip). Mirror a backward-bending shin about the hinge plane.
		{
			const FVector Hip = Pos(R_ThighL + O), Knee = Pos(R_ShinL + O), Ankle = Pos(R_FootL + O);
			const FVector Th = (Knee - Hip).GetSafeNormal();
			const FVector Sh = (Ankle - Knee).GetSafeNormal();
			FVector Hinge = FVector::CrossProduct(Th, -St.Fwd).GetSafeNormal();   // lateral axis
			if (Hinge.IsNearlyZero()) Hinge = St.Lat;
			const double Bend = SignedAngle(Th, Sh, Hinge);   // sign: depends on hinge; backward check uses forward offset
			const double FwdOff = FVector::DotProduct(FVector::VectorPlaneProject(Sh, Th), St.Fwd);
			const double BendMag = FMath::Acos(FMath::Clamp(FVector::DotProduct(Th, Sh), -1.0, 1.0));
			if (FwdOff > 0.06 && BendMag > 0.10)
			{
				// reflect the shin direction across the plane spanned by the thigh and the hinge axis
				FVector N = FVector::CrossProduct(Th, Hinge).GetSafeNormal();
				FVector ShM = Sh - 2.0 * FVector::DotProduct(Sh, N) * N;
				const FQuat Q = FQuat::FindBetweenNormals(Sh, ShM.GetSafeNormal());
				RotateSubtree(CS, RS, Shin, Knee, Q);
				++St.KneeFixed;
			}
			(void)Bend;
		}
	}

	for (int32 S = 0; S < 2; ++S)
		{
			const int32 A = S * 3;
			const int32 U = R[R_UArmL + A], E = R[R_FArmL + A], H = R[R_HandL + A];
			if (U == INDEX_NONE || E == INDEX_NONE || H == INDEX_NONE || H >= CS.Num()) continue;
			const bool bRaised = S == 0 ? St.bArmsUpL : St.bArmsUpR;
			if (bRaised)
			{
				const FVector Sh = Pos(R_UArmL + A);
				const FVector Dir = (Pos(R_FArmL + A) - Sh).GetSafeNormal();
				if (Dir.Z > 0.0)
				{
					FVector Target = Dir;
					Target.Z = -Dir.Z;
					const FQuat Q = FQuat::FindBetweenNormals(Dir, Target.GetSafeNormal());
					RotateSubtree(CS, RS, U, Sh, Q);
					++St.ArmFixed;
				}
			}
			// Elbow: the forearm folds forward only.
			{
				const FVector Sh = Pos(R_UArmL + A), El = Pos(R_FArmL + A), Wr = Pos(R_HandL + A);
				const FVector Ua = (El - Sh).GetSafeNormal();
				const FVector Fa = (Wr - El).GetSafeNormal();
				const double BendMag = FMath::Acos(FMath::Clamp(FVector::DotProduct(Ua, Fa), -1.0, 1.0));
				// backward bend: forearm deviates behind the upper arm's forward side, measured against the body's forward
				const FVector Dev = FVector::VectorPlaneProject(Fa, Ua);
				FVector FwdRef = FVector::VectorPlaneProject(St.Fwd, Ua);
				if (FwdRef.SizeSquared() < 0.05)
				{
					FwdRef = FVector::VectorPlaneProject(Up, Ua);
				}
				FwdRef.Normalize();
				if (BendMag > 0.15 && FVector::DotProduct(Dev.GetSafeNormal(), FwdRef) < -0.35 && Dev.Size() > 0.1)
				{
					FVector N = FVector::CrossProduct(Ua, FVector::CrossProduct(FwdRef, Ua)).GetSafeNormal();
					// mirror across the plane containing the upper arm and the forward reference
					FVector PlaneN = FVector::CrossProduct(Ua, FwdRef).GetSafeNormal();
					FVector FaM = Fa - 2.0 * FVector::DotProduct(Fa, PlaneN) * PlaneN;
					(void)N;
					const FQuat Q = FQuat::FindBetweenNormals(Fa, FaM.GetSafeNormal());
					RotateSubtree(CS, RS, E, El, Q);
					++St.ElbowFixed;
				}
			}
		}
}

void AFpvWarAgent::InstallRigFix()
{
	if (RigFixDisabled() || !Skel || !Skel->GetSkeletalMeshAsset())
	{
		return;
	}
	TSharedPtr<FFpvRigFixState> St = BuildState(Skel, SeqRun.Get(), SeqWalk.Get(), SeqIdle.Get());
	GRigStates.Add(Skel, St);
	if (!GRigHandles.Contains(Skel))
	{
		TWeakObjectPtr<USkeletalMeshComponent> Weak = Skel;
		FDelegateHandle H = Skel->RegisterOnBoneTransformsFinalizedDelegate(FOnBoneTransformsFinalizedMultiCast::FDelegate::CreateLambda([Weak]()
		{
			USkeletalMeshComponent* C = Weak.Get();
			if (!C || C->IsSimulatingPhysics())
			{
				return;
			}
			TSharedPtr<FFpvRigFixState>* Found = GRigStates.Find(Weak);
			if (!Found || !(*Found)->bValid || (*Found)->Mesh.Get() != C->GetSkeletalMeshAsset())
			{
				return;
			}
			TArray<FTransform>& CS = const_cast<TArray<FTransform>&>(C->GetComponentSpaceTransforms());
			const FReferenceSkeleton& RS = C->GetSkeletalMeshAsset()->GetRefSkeleton();
			if (CS.Num() == RS.GetNum())
			{
				CorrectPose(**Found, RS, CS);
			}
		}));
		GRigHandles.Add(Skel, H);
	}
	for (auto It = GRigStates.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------
// Ragdoll: anatomical limits per joint class, derived from the skeleton (so they hold for any physics asset).
// ---------------------------------------------------------------------------------------------------------------

enum class EJoint : uint8 { None, Knee, Elbow, Hip, Shoulder, Spine, Neck, Head, Ankle, Wrist, Clavicle };

static EJoint ClassifyJoint(const FString& L)
{
	if (Ignored(L))
	{
		return EJoint::None;
	}
	if (Any(L, { TEXT("lowerleg"), TEXT("lower_leg"), TEXT("calf"), TEXT("shin") })) return EJoint::Knee;
	if (Any(L, { TEXT("knee") }) && !L.Contains(TEXT("knee_") )) return EJoint::Knee;
	if (Any(L, { TEXT("forearm"), TEXT("lowerarm"), TEXT("lower_arm"), TEXT("elbow") })) return EJoint::Elbow;
	if (Any(L, { TEXT("upleg"), TEXT("upperleg"), TEXT("upper_leg"), TEXT("thigh") })) return EJoint::Hip;
	if (Any(L, { TEXT("upperarm"), TEXT("upper_arm"), TEXT("arm_stretch") })) return EJoint::Shoulder;
	if (Any(L, { TEXT("toe") })) return EJoint::None;
	if (Any(L, { TEXT("foot"), TEXT("ankle") })) return EJoint::Ankle;
	if (Any(L, { TEXT("hand"), TEXT("wrist") })) return EJoint::Wrist;
	if (Any(L, { TEXT("clavicle"), TEXT("shoulder") })) return EJoint::Clavicle;
	if (Any(L, { TEXT("neck") })) return EJoint::Neck;
	if (Any(L, { TEXT("head") })) return EJoint::Head;
	if (Any(L, { TEXT("spine"), TEXT("chest"), TEXT("torso") })) return EJoint::Spine;
	if (Any(L, { TEXT("leg") })) return L.Contains(TEXT("left")) || L.Contains(TEXT("right")) || SideOk(L, -1) || SideOk(L, 1) ? EJoint::Hip : EJoint::None;
	if (Any(L, { TEXT("arm") })) return EJoint::Shoulder;
	return EJoint::None;
}

void AFpvWarAgent::ApplyAnatomicalLimits()
{
	if (RigFixDisabled() || !Skel || !Skel->GetSkeletalMeshAsset())
	{
		return;
	}
	const FReferenceSkeleton& RS = Skel->GetSkeletalMeshAsset()->GetRefSkeleton();
	TSharedPtr<FFpvRigFixState>* Found = GRigStates.Find(Skel);
	FVector Fwd = FVector::YAxisVector, Lat = FVector::XAxisVector;
	TArray<FTransform> RefCS;
	RefComponentSpace(RS, RefCS);
	if (Found && (*Found)->bValid)
	{
		Fwd = (*Found)->Fwd;
		Lat = (*Found)->Lat;
	}

	// Component-space pose at the moment the ragdoll starts: the reference for "straight" is the rest pose, but the
	// current pose tells us nothing we need; limits are absolute relative to the rest pose.
	for (FConstraintInstance* C : Skel->Constraints)
	{
		if (!C || C->IsTerminated() || C->IsBroken())
		{
			continue;
		}
		const FName Child = C->ConstraintBone1;
		const int32 ChildBone = RS.FindBoneIndex(Child);
		if (ChildBone == INDEX_NONE)
		{
			continue;
		}
		FString L = Child.ToString().ToLower();
		EJoint J = ClassifyJoint(L);
		// Mixamo / generic: "LeftLeg" under "LeftUpLeg" is the shin; "LeftLeg" with no upleg parent chain is the thigh.
		if (J == EJoint::Hip && L.Contains(TEXT("leg")) && !Any(L, { TEXT("upleg"), TEXT("upperleg"), TEXT("thigh") }))
		{
			const int32 P = RS.GetParentIndex(ChildBone);
			const FString PL = P != INDEX_NONE ? RS.GetBoneName(P).ToString().ToLower() : FString();
			if (Any(PL, { TEXT("upleg"), TEXT("upperleg"), TEXT("thigh"), TEXT("leg") }) && !PL.Contains(TEXT("hips")))
			{
				J = EJoint::Knee;
			}
		}
		if (J == EJoint::None)
		{
			continue;
		}
		FBodyInstance* B1 = Skel->GetBodyInstance(C->ConstraintBone1);
		FBodyInstance* B2 = Skel->GetBodyInstance(C->ConstraintBone2);
		if (!B1 || !B2)
		{
			continue;
		}
		// Body transforms as they would be in the rest pose: limits are measured from the straight rest pose, not from
		// whatever pose the ragdoll starts in.
		const FTransform CW0 = Skel->GetComponentTransform();
		auto RestBody = [&](FBodyInstance* B) -> FTransform
		{
			const int32 Bone = B->InstanceBoneIndex;
			const FTransform Cur = B->GetUnrealWorldTransform();
			if (Bone == INDEX_NONE)
			{
				return Cur;
			}
			const FTransform BoneCur = Skel->GetBoneTransform(Bone);
			const FTransform BoneRest = RefCS[Bone] * CW0;
			return Cur * BoneCur.Inverse() * BoneRest;
		};
		const FTransform W1 = RestBody(B1);
		const FTransform W2 = RestBody(B2);

		// Axes in world space from the component frame (rest orientation of the mesh component).
		const FTransform CW = Skel->GetComponentTransform();
		const FVector WLat = CW.TransformVectorNoScale(Lat).GetSafeNormal();
		const FVector WFwd = CW.TransformVectorNoScale(Fwd).GetSafeNormal();
		const FVector WUp = CW.TransformVectorNoScale(FVector::UpVector).GetSafeNormal();

		// Bone direction (rest) of the child bone, world.
		auto BoneDir = [&](int32 Bone) -> FVector
		{
			FVector D = FVector::ZeroVector;
			const FVector Here = CW0.TransformPosition(RefCS[Bone].GetLocation());
			for (int32 k = 0; k < RS.GetNum(); ++k)
			{
				if (RS.GetParentIndex(k) == Bone && !Ignored(RS.GetBoneName(k).ToString().ToLower()))
				{
					D = CW0.TransformPosition(RefCS[k].GetLocation()) - Here;
					break;
				}
			}
			if (D.IsNearlyZero())
			{
				const int32 P = RS.GetParentIndex(Bone);
				D = P != INDEX_NONE ? Here - CW0.TransformPosition(RefCS[P].GetLocation()) : FVector::UpVector;
			}
			return D.GetSafeNormal();
		};

		FVector TwistAxis, SwingRef;
		float Twist = 10.0f, Swing1 = 10.0f, Swing2 = 10.0f, Bias = 0.0f;
		bool bHinge = false;
		switch (J)
		{
		case EJoint::Knee:
			// Hinge about the lateral axis; the shin folds backward only, 0..150 deg.
			bHinge = true; TwistAxis = WLat; Twist = 75.0f; Bias = 75.0f; Swing1 = 4.0f; Swing2 = 4.0f;
			break;
		case EJoint::Elbow:
			// Hinge: forearm folds forward only, 0..150 deg. Hinge axis is perpendicular to the forearm and the forward bend.
			bHinge = true; TwistAxis = FVector::CrossProduct(BoneDir(ChildBone), WFwd).GetSafeNormal(); Twist = 75.0f; Bias = -75.0f; Swing1 = 4.0f; Swing2 = 4.0f;
			if (TwistAxis.IsNearlyZero()) TwistAxis = WLat;
			break;
		case EJoint::Hip:
			TwistAxis = BoneDir(ChildBone); Twist = 35.0f; Swing1 = 70.0f; Swing2 = 35.0f; break;
		case EJoint::Shoulder:
			TwistAxis = BoneDir(ChildBone); Twist = 60.0f; Swing1 = 85.0f; Swing2 = 85.0f; break;
		case EJoint::Spine:
			TwistAxis = WUp; Twist = 20.0f; Swing1 = 25.0f; Swing2 = 18.0f; break;
		case EJoint::Neck:
		case EJoint::Head:
			TwistAxis = WUp; Twist = 40.0f; Swing1 = 30.0f; Swing2 = 25.0f; break;
		case EJoint::Ankle:
			TwistAxis = BoneDir(ChildBone); Twist = 15.0f; Swing1 = 30.0f; Swing2 = 15.0f; break;
		case EJoint::Wrist:
			TwistAxis = BoneDir(ChildBone); Twist = 25.0f; Swing1 = 45.0f; Swing2 = 20.0f; break;
		case EJoint::Clavicle:
			TwistAxis = BoneDir(ChildBone); Twist = 10.0f; Swing1 = 20.0f; Swing2 = 15.0f; break;
		default:
			continue;
		}
		TwistAxis = TwistAxis.GetSafeNormal();
		// Secondary axis: for hinges, the child bone direction (so swing is measured from straight); otherwise an axis perpendicular to twist.
		if (bHinge)
		{
			SwingRef = FVector::VectorPlaneProject(BoneDir(ChildBone), TwistAxis).GetSafeNormal();
		}
		else
			{
				SwingRef = FVector::VectorPlaneProject(FMath::Abs(FVector::DotProduct(TwistAxis, WFwd)) < 0.9 ? WFwd : WUp, TwistAxis).GetSafeNormal();
			}
		if (SwingRef.IsNearlyZero())
			{
				SwingRef = FVector::VectorPlaneProject(WUp, TwistAxis).GetSafeNormal();
			}
		const FVector L1Pri = W1.InverseTransformVectorNoScale(TwistAxis).GetSafeNormal();
		const FVector L1Sec = W1.InverseTransformVectorNoScale(SwingRef).GetSafeNormal();
		const FVector L2Pri = W2.InverseTransformVectorNoScale(TwistAxis).GetSafeNormal();
		const FVector L2Sec = W2.InverseTransformVectorNoScale(SwingRef).GetSafeNormal();
		C->SetRefOrientation(EConstraintFrame::Frame1, L1Pri, L1Sec);
		if (bHinge)
		{
			// One-way hinge: UE twist limits are symmetric about the reference, so twist frame 2 by the bias.
			// The straight rest pose then sits at one end of the 150 deg range (AngularRotationOffset is not applied to skeletal constraints).
			const FQuat Bq(TwistAxis, FMath::DegreesToRadians(Bias));
			const FVector Sec2 = Bq.RotateVector(SwingRef).GetSafeNormal();
			C->SetRefOrientation(EConstraintFrame::Frame2, W2.InverseTransformVectorNoScale(TwistAxis).GetSafeNormal(), W2.InverseTransformVectorNoScale(Sec2).GetSafeNormal());
		}
		else
		{
			C->SetRefOrientation(EConstraintFrame::Frame2, L2Pri, L2Sec);
		}
		C->SetLinearXLimit(LCM_Locked, 0.0f);
		C->SetLinearYLimit(LCM_Locked, 0.0f);
		C->SetLinearZLimit(LCM_Locked, 0.0f);
		if (bHinge)
			{
				C->SetAngularSwing1Limit(ACM_Limited, Swing1);
				C->SetAngularSwing2Limit(ACM_Limited, Swing2);
			}
			else
				{
					C->SetAngularSwing1Limit(ACM_Limited, Swing1);
					C->SetAngularSwing2Limit(ACM_Limited, Swing2);
				}
		C->SetAngularTwistLimit(ACM_Limited, Twist);
		C->ProfileInstance.ConeLimit.bSoftConstraint = false;
		C->ProfileInstance.TwistLimit.bSoftConstraint = false;
		C->ProfileInstance.ConeLimit.Restitution = 0.0f;
		C->ProfileInstance.TwistLimit.Restitution = 0.0f;
	}
	// Damping so limbs settle instead of flailing.
	for (FBodyInstance* B : Skel->Bodies)
		{
			if (B)
			{
				B->LinearDamping = FMath::Max(B->LinearDamping, 0.3f);
				B->AngularDamping = FMath::Max(B->AngularDamping, 1.5f);
				B->UpdateDampingProperties();
			}
		}
}
