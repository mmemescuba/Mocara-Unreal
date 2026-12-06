// Added batch automation entry point in the downstream fork.
// Reuses the upstream Mocara importer and retargeter; no model service is needed.
#include "CoreMinimal.h"
#include "MocaraBvhImporter.h"
#include "MocaraRetargeter.h"
#include "MocaraTargetProfile.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Rig/IKRigDefinition.h"
#include "Retargeter/IKRetargeter.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/Guid.h"

DEFINE_LOG_CATEGORY_STATIC(LogMocaraBatch, Log, All);

namespace
{
void BatchRetarget(const TArray<FString>& Args)
{
    // Opt in at process launch. The caller must use a disposable project.
    if (!FParse::Param(FCommandLine::Get(), TEXT("MocaraBatchLab")))
    {
        UE_LOG(LogMocaraBatch, Error, TEXT("MOCARA_BATCH_FAIL: requires -MocaraBatchLab in an isolated project"));
        return;
    }
    if (Args.Num() != 2 || !Args[1].StartsWith(TEXT("/Game/")))
    {
        UE_LOG(LogMocaraBatch, Error, TEXT("MOCARA_BATCH_FAIL: usage Mocara.BatchRetarget <absolute-bvh> <target-mesh-object-path>"));
        return;
    }
    const FString Bvh = FPaths::ConvertRelativePathToFull(Args[0]);
    const int64 Size = IFileManager::Get().FileSize(*Bvh);
    if (!FPaths::GetExtension(Bvh).Equals(TEXT("bvh"), ESearchCase::IgnoreCase) || Size <= 0 || Size > 64LL * 1024 * 1024)
    {
        UE_LOG(LogMocaraBatch, Error, TEXT("MOCARA_BATCH_FAIL: invalid BVH"));
        return;
    }
    FString Error;
    FMocaraTargetProfile Profile;
    USkeletalMesh* Target = FMocaraRetargeter::ResolveTargetMesh(FSoftObjectPath(Args[1]), Profile, Error);
    if (!Target || !Target->GetSkeleton())
    {
        UE_LOG(LogMocaraBatch, Error, TEXT("MOCARA_BATCH_FAIL: explicit target resolution failed: %s"), *Error);
        return;
    }
    // Every invocation gets its own package namespace: no overwrite of earlier assets.
    const FString Dest = TEXT("/Game/Mocara/Batch/Run_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FMocaraImportedClip Clip;
    if (!FMocaraBvhImporter::ImportFile(Bvh, Dest, TEXT("AS_Source"), false, Clip, Error, true)
        || !Clip.Mesh || !Clip.Sequence || !Clip.Skeleton || !Clip.bAllAssetsSaved)
    {
        UE_LOG(LogMocaraBatch, Error, TEXT("MOCARA_BATCH_FAIL: import/save failed: %s"), *Error);
        return;
    }
    UIKRigDefinition* SourceRig = FMocaraRetargeter::EnsureIkRig(Clip.Mesh, Dest, TEXT("IK_Source"), true);
    UIKRigDefinition* TargetRig = FMocaraRetargeter::EnsureIkRig(Target, Dest, TEXT("IK_Target"), false);
    UIKRetargeter* Retargeter = FMocaraRetargeter::EnsureRetargeter(SourceRig, TargetRig, Dest, TEXT("RTG_SourceToTarget"));
    if (!SourceRig || !TargetRig || !Retargeter)
    {
        UE_LOG(LogMocaraBatch, Error, TEXT("MOCARA_BATCH_FAIL: rig setup failed"));
        return;
    }
    UAnimSequence* Result = FMocaraRetargeter::Retarget(Clip.Sequence, Clip.Mesh, Target, Profile, Retargeter, Dest, TEXT("AS_Target"), Error);
    if (!Result || Result->GetSkeleton() != Target->GetSkeleton()
        || !FMath::IsFinite(Result->GetPlayLength()) || Result->GetPlayLength() <= 0
        || FMath::Abs(Result->GetPlayLength() - Clip.Sequence->GetPlayLength()) > 0.1f
        || !Result->GetPathName().StartsWith(Dest + TEXT("/")))
    {
        UE_LOG(LogMocaraBatch, Error, TEXT("MOCARA_BATCH_FAIL: target animation validation failed: %s"), *Error);
        return;
    }
    bool bSaved = true;
    for (UObject* Asset : TArray<UObject*>{Clip.Skeleton, Clip.Mesh, Clip.Sequence, SourceRig, TargetRig, Retargeter, Result})
    {
        bSaved &= FMocaraBvhImporter::SaveGeneratedAsset(Asset);
    }
    if (!bSaved)
    {
        UE_LOG(LogMocaraBatch, Error, TEXT("MOCARA_BATCH_FAIL: package save failed"));
        return;
    }
    UE_LOG(LogMocaraBatch, Display, TEXT("MOCARA_BATCH_CANDIDATE asset=%s target=%s skeleton=%s duration=%.3f visual_qa=pending gameplay=not_modified"),
        *Result->GetPathName(), *Target->GetPathName(), *Target->GetSkeleton()->GetPathName(), Result->GetPlayLength());
}
}

static FAutoConsoleCommand GMocaraBatchRetargetCommand(
    TEXT("Mocara.BatchRetarget"),
    TEXT("Import and save one BVH on an explicit target in an isolated batch lab."),
    FConsoleCommandWithArgsDelegate::CreateStatic(&BatchRetarget));
