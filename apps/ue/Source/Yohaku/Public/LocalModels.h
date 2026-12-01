#pragma once
#include "CoreMinimal.h"
#include "SceneDocument.h"
#include "ProductSource.h"
#include "HAL/PlatformProcess.h"
namespace Yohaku
{
struct FGeneratedMesh
{
    TArray<FVector> Vertices;
    TArray<int32> Triangles;
    TArray<FVector2D> UVs;
    TArray<FLinearColor> Colors;
    TArray<int32> Glass; // triangle numbers drawn as window glass, ascending
};
struct FModelColor
{
    FString Key, Name;
    TArray<FAsset> Versions;
};
struct FModelProduct
{
    FString Key, Name;
    TArray<FModelColor> Colors;
};
TArray<FModelProduct> GroupModelLibrary(const TArray<FAsset> &Assets);
class FLocalModels
{
  public:
    static FString Root();
    static bool Resolve(const FString &Id, const FString &Hash, FAsset &Out, FString &Error);
    static bool ReadMesh(const FAsset &, FGeneratedMesh &, FString &Error);
    static bool ReadGenerationSource(const FAsset &, FProductSource &, FGuid &Candidate, FString &Error, bool bSurfaceOnly);
    static bool CoarseContainsSurface(const FAsset&,const FGeneratedMesh&);
    static bool Publish(const FString &JobDirectory, FAsset &, FString &Error);
    static bool InstallBundled(int32 &Added, FString &Error);
    static bool StageDeletion(const FString &Id, FString &Staged, FString &Error);
    static TArray<FAsset> List(bool IncludeHidden = false, FString *Error = nullptr);
    static bool SetLibraryHidden(const TArray<FString> &Ids, bool Hidden, FString &Error);
    static bool ReadHidden(TSet<FString> &Ids, FString &Error);
};
class FLocalGeneration
{
  public:
    ~FLocalGeneration();
    bool Available() const;
    bool Start(const FProductSource &, const FGuid &Candidate, const FString &Variant, FString &Error,
               const FString &SurfaceModel = {}, const FString &SurfaceHash = {}, bool bFreshShape = false);
    void Poll();
    void Cancel();
    bool Busy() const { return Handle.IsValid(); }
    const FString &JobDirectoryForDiagnostics() const { return JobDirectory; }
    FString Status;
    TOptional<FAsset> Result;

  private:
    FProcHandle Handle;
    void *ProcessGroup = nullptr;
    void CloseProcessGroup();
    FString JobDirectory;
    uint32 ProcessId = 0;
    double Started = 0;
};
} // namespace Yohaku
