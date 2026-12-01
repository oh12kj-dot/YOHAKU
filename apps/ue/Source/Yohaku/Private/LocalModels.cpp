#include "LocalModels.h"
#include "DesktopIntegration.h"
#include "GenerationJobStorage.h"
#include "DimensionFitValidation.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Internationalization/Regex.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Windows/WindowsHWrapper.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"
namespace Yohaku
{
namespace
{
bool Match(const FString &S, const TCHAR *Pattern)
{
    FRegexMatcher M(FRegexPattern(Pattern), S);
    return M.FindNext() && M.GetMatchBeginning() == 0 && M.GetMatchEnding() == S.Len();
}
bool Hash(const FString &S)
{
    return Match(S, TEXT("^[0-9a-f]{64}$"));
}
bool AssetId(const FString &S)
{
    return Match(S, TEXT("^study-(hy3d|triposr|analytic|mv)-[0-9a-f]{32}$"));
}
FString BundledDeletionRecord(const FString &Id)
{
    return FLocalModels::Root() / (Id + TEXT(".recycled"));
}
bool PortoRecipe(const FProductSource &P, const FProductVariant &V)
{
    return P.ProductId == TEXT("118522") && P.Name == TEXT("JOURNAL STANDARD FURNITURE PORTO DINING TABLE SMALL") &&
           P.WidthMm == 1000 && P.DepthMm == 750 && P.HeightMm == 720 &&
           ((V.Id == TEXT("23834") && V.Name == TEXT("ナチュラル")) ||
            (V.Id == TEXT("23835") && V.Name == TEXT("ブラウン")));
}
FString AnalyticProfile(const FProductSource &P, const FProductVariant &V)
{
    if (PortoRecipe(P, V)) return TEXT("porto-small-photo-v1");
    if (P.ProductId == TEXT("105853") && P.Name == TEXT("greeniche original furniture AV Board 1200") &&
        P.WidthMm == 1200 && P.DepthMm == 400 && P.HeightMm == 450 && V.Id == TEXT("16357") &&
        V.Name == TEXT("ウォルナット") && V.ImageUrl == TEXT("https://static2.flymee.jp/product_images/525b-105853/202009231745471422.jpg"))
        return TEXT("greeniche-av1200-walnut-photo-v1");
    if (P.ProductId == TEXT("own-5b6274b547ab9031517b05bfd5ad5594") &&
        P.WidthMm == 800 && P.DepthMm == 600 && P.HeightMm == 600 && V.Id == TEXT("1") &&
        V.ImageUrl == P.SourceUrl + TEXT("234591af4e63d087f178b2bb37d65f11.jpg"))
        return TEXT("owned-dining-table-photo-v1");
    return FString();
}
bool ObjectFile(const FString &Path, int64 Max, TSharedPtr<FJsonObject> &Out, FString *Digest = nullptr)
{
    TArray<uint8> Bytes;
    const int64 Size = IFileManager::Get().FileSize(*Path);
    if (Size < 1 || Size > Max || !FFileHelper::LoadFileToArray(Bytes, *Path) || Bytes.Num() > Max || Bytes.Contains(0))
        return false;
    if (Digest)
        *Digest = Sha256(Bytes);
    FUTF8ToTCHAR Decoded(reinterpret_cast<const ANSICHAR *>(Bytes.GetData()), Bytes.Num());
    FString S(Decoded.Length(), Decoded.Get());
    FTCHARToUTF8 Encoded(*S);
    if (Encoded.Length() != Bytes.Num() || FMemory::Memcmp(Encoded.Get(), Bytes.GetData(), Bytes.Num()))
        return false;
    return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(S), Out) && Out.IsValid();
}
// Verification cache (ADR-041). File digests are reused only while the file's full path, size, creation and
// last-write times (100ns FILETIME) are unchanged; heavy checks (mesh parse/containment, PNG decode) are recorded
// by content-derived keys that include the digest. Every structural JSON check still runs on each call, and the
// bytes actually rendered (mesh.json, texture maps) are hashed again when they are loaded for display.
struct FVerificationCache
{
    FCriticalSection Lock;
    FString LoadedFrom;
    TMap<FString, FString> Files;
    TSet<FString> Passed;
    bool Dirty = false;
};
FVerificationCache &VerificationCache()
{
    static FVerificationCache Cache;
    return Cache;
}
FString VerificationCachePath() { return FLocalModels::Root() / TEXT("verification-cache.json"); }
void EnsureVerificationCacheLoaded(FVerificationCache &C)
{
    const FString Path = VerificationCachePath();
    if (C.LoadedFrom == Path) return;
    C.LoadedFrom = Path; C.Files.Reset(); C.Passed.Reset(); C.Dirty = false;
    TSharedPtr<FJsonObject> O; const TSharedPtr<FJsonObject> *Files = nullptr; const TArray<TSharedPtr<FJsonValue>> *Passed = nullptr;
    double Version = 0;
    if (!ObjectFile(Path, 16 * 1024 * 1024, O) || !O->TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
        !O->TryGetObjectField(TEXT("files"), Files) || !O->TryGetArrayField(TEXT("passed"), Passed)) return;
    for (const auto &Entry : (*Files)->Values)
    {
        FString Digest;
        if (Entry.Value->TryGetString(Digest) && Hash(Digest)) C.Files.Add(FString(*Entry.Key), Digest);
    }
    for (const auto &Value : *Passed) { FString Key; if (Value->TryGetString(Key)) C.Passed.Add(Key); }
}
void SaveVerificationCache()
{
    auto &C = VerificationCache();
    FScopeLock Guard(&C.Lock);
    if (!C.Dirty || C.LoadedFrom.IsEmpty()) return;
    if (C.Files.Num() > 50000 || C.Passed.Num() > 50000) { C.Files.Reset(); C.Passed.Reset(); }
    auto O = MakeShared<FJsonObject>(), Files = MakeShared<FJsonObject>();
    O->SetNumberField(TEXT("version"), 1);
    for (const auto &Entry : C.Files) Files->SetStringField(Entry.Key, Entry.Value);
    O->SetObjectField(TEXT("files"), Files);
    TArray<TSharedPtr<FJsonValue>> Passed;
    for (const auto &Key : C.Passed) Passed.Add(MakeShared<FJsonValueString>(Key));
    O->SetArrayField(TEXT("passed"), Passed);
    FString Json;
    FJsonSerializer::Serialize(O, TJsonWriterFactory<>::Create(&Json));
    const FString Temp = C.LoadedFrom + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
    if (FFileHelper::SaveStringToFile(Json, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
        ::MoveFileExW(*Temp, *C.LoadedFrom, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        C.Dirty = false;
    else
        IFileManager::Get().Delete(*Temp, false, true, true);
}
// Identity of the file's current content: path, size and NTFS times. ChangeTime is updated by the file system on
// every content or metadata change (including copies over the file and SetFileTime), so it is not preserved by
// ordinary copy tools the way LastWriteTime is.
bool FileIdentity(const FString &Path, int64 &Size, FString &Key)
{
    const FString Full = FPaths::ConvertRelativePathToFull(Path);
    HANDLE File = ::CreateFileW(*Full, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (File == INVALID_HANDLE_VALUE) return false;
    FILE_BASIC_INFO Basic; FILE_STANDARD_INFO Standard;
    const bool Ok = ::GetFileInformationByHandleEx(File, FileBasicInfo, &Basic, sizeof(Basic)) &&
                    ::GetFileInformationByHandleEx(File, FileStandardInfo, &Standard, sizeof(Standard)) &&
                    !Standard.Directory;
    ::CloseHandle(File);
    if (!Ok) return false;
    Size = Standard.EndOfFile.QuadPart;
    Key = FString::Printf(TEXT("%s|%lld|%lld|%lld|%lld"), *Full.ToLower(), Size, Basic.LastWriteTime.QuadPart,
                          Basic.ChangeTime.QuadPart, Basic.CreationTime.QuadPart);
    return true;
}
// True when the file exists, is 1..Max bytes and its SHA-256 equals Expected. Bytes, when requested, are always
// read from disk (a cache hit without Bytes skips the read entirely).
bool DigestMatches(const FString &Path, int64 Max, const FString &Expected, TArray<uint8> *Bytes = nullptr)
{
    if (!Hash(Expected)) return false;
    int64 Size = 0; FString Key;
    if (!FileIdentity(Path, Size, Key) || Size < 1 || Size > Max) return false;
    auto &C = VerificationCache();
    if (!Bytes)
    {
        FScopeLock Guard(&C.Lock);
        EnsureVerificationCacheLoaded(C);
        if (const FString *Known = C.Files.Find(Key)) return *Known == Expected;
    }
    TArray<uint8> Local; TArray<uint8> &Read = Bytes ? *Bytes : Local;
    if (!FFileHelper::LoadFileToArray(Read, *Path) || Read.Num() != Size) return false;
    const FString Digest = Sha256(Read);
    {
        FScopeLock Guard(&C.Lock);
        EnsureVerificationCacheLoaded(C);
        FString &Slot = C.Files.FindOrAdd(Key);
        if (Slot != Digest) { Slot = Digest; C.Dirty = true; }
    }
    return Digest == Expected;
}
bool CheckPassed(const FString &Key)
{
    auto &C = VerificationCache();
    FScopeLock Guard(&C.Lock);
    EnsureVerificationCacheLoaded(C);
    return C.Passed.Contains(Key);
}
void RecordPassed(const FString &Key)
{
    auto &C = VerificationCache();
    FScopeLock Guard(&C.Lock);
    EnsureVerificationCacheLoaded(C);
    bool Already = false;
    C.Passed.Add(Key, &Already);
    if (!Already) C.Dirty = true;
}
// Hash-verified PNG whose decoded size equals Width x Height. The decode result is cached by digest and size.
bool PngMatches(const FString &Path, const FString &Expected, double Width, double Height)
{
    const FString Key = FString::Printf(TEXT("png|%s|%.0f|%.0f"), *Expected, Width, Height);
    if (DigestMatches(Path, 16 * 1024 * 1024, Expected) && CheckPassed(Key)) return true;
    TArray<uint8> Bytes;
    if (!DigestMatches(Path, 16 * 1024 * 1024, Expected, &Bytes)) return false;
    auto &Images = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
    auto Decoder = Images.CreateImageWrapper(EImageFormat::PNG);
    TArray64<uint8> Pixels;
    if (!Decoder.IsValid() || !Decoder->SetCompressed(Bytes.GetData(), Bytes.Num()) || Decoder->GetWidth() != Width ||
        Decoder->GetHeight() != Height || !Decoder->GetRaw(ERGBFormat::RGBA, 8, Pixels))
        return false;
    RecordPassed(Key);
    return true;
}
bool Vec(const TSharedPtr<FJsonValue> &Value, FVector &V)
{
    const TArray<TSharedPtr<FJsonValue>> *A;
    if (!Value || !Value->TryGetArray(A) || A->Num() != 3 || !(*A)[0]->TryGetNumber(V.X) ||
        !(*A)[1]->TryGetNumber(V.Y) || !(*A)[2]->TryGetNumber(V.Z))
        return false;
    return !V.ContainsNaN() && V.GetAbsMax() <= 60000;
}
bool AppearanceFallback(const TSharedPtr<FJsonObject> &Object, double &Fraction, FVector &Rgb)
{
    FString Mode, Reason;
    if (!Object || Object->Values.Num() != 4 ||
        !Object->TryGetStringField(TEXT("mode"), Mode) || Mode != TEXT("foreground-color-estimate") ||
        !Object->TryGetStringField(TEXT("reason"), Reason) || Reason != TEXT("insufficient-confirmed-texture-coverage") ||
        !Object->TryGetNumberField(TEXT("measuredProjectedFraction"), Fraction) || !FMath::IsFinite(Fraction) || Fraction < 0 || Fraction > .15 ||
        !Vec(Object->TryGetField(TEXT("foregroundRgb")), Rgb) || Rgb.GetMin() < 0 || Rgb.GetMax() > 1) return false;
    return true;
}
bool GeneratedMaterialEvidence(const FString &Directory,const TSharedPtr<FJsonObject> &Evidence,const TSharedPtr<FJsonObject> &Plan)
{
    if(!Evidence->HasField(TEXT("materialGeneration")))return true;
    const TSharedPtr<FJsonObject> *Block=nullptr,*Closeup=nullptr;TSharedPtr<FJsonObject> R;FString Expected,Digest;
    if(!Evidence->TryGetObjectField(TEXT("materialGeneration"),Block)||(*Block)->Values.Num()!=1||!(*Block)->TryGetStringField(TEXT("recordSha256"),Expected)||!Hash(Expected)||
       !ObjectFile(Directory/TEXT("generated-material.json"),1024*1024,R,&Digest)||Digest!=Expected||R->Values.Num()!=20||
       !Evidence->TryGetObjectField(TEXT("closeupMaterial"),Closeup))return false;
    auto Same=[](const TSharedPtr<FJsonValue> &A,const TSharedPtr<FJsonValue> &B){return FJsonValue::CompareEqual(*A,*B);};
    FString Mode,Id,SourceHash,Decoded,Decoding,ScaleStatus,Content;double Version=0,Scale=0;
    if(!R->TryGetNumberField(TEXT("version"),Version)||Version!=1||!R->TryGetStringField(TEXT("mode"),Mode)||Mode!=TEXT("local-photo-conditioned-generated-material-v1")||
       !R->TryGetStringField(TEXT("sourceId"),Id)||Id!=(*Closeup)->GetStringField(TEXT("sourceId"))||
       !R->TryGetStringField(TEXT("sourceSha256"),SourceHash)||!Hash(SourceHash)||
       !R->TryGetStringField(TEXT("decodedRoiSha256"),Decoded)||Decoded!=(*Closeup)->GetStringField(TEXT("sampleSha256"))||
       !R->TryGetStringField(TEXT("decoding"),Decoding)||Decoding!=TEXT("exif-transpose-rgb")||!R->HasTypedField<EJson::Array>(TEXT("roiPixels"))||!Same(R->TryGetField(TEXT("roiPixels")),(*Closeup)->TryGetField(TEXT("roiPixels")))||
       !R->TryGetNumberField(TEXT("tileScaleMm"),Scale)||!FMath::IsFinite(Scale)||Scale<10||Scale>2000||
       !R->TryGetStringField(TEXT("scaleStatus"),ScaleStatus)||ScaleStatus!=TEXT("estimated-not-calibrated")||
       !R->TryGetStringField(TEXT("contentStatus"),Content)||Content!=TEXT("generated-approximation-not-observed-texels"))return false;
    bool Bound=false;for(const auto &S:Evidence->GetArrayField(TEXT("sources")))if(S->AsObject()->GetStringField(TEXT("id"))==Id&&S->AsObject()->GetStringField(TEXT("sha256"))==SourceHash)Bound=true;if(!Bound)return false;
    const TSharedPtr<FJsonObject> *Execution=nullptr,*Submission=nullptr,*History=nullptr,*Workflow=nullptr,*Runtime=nullptr,*Status=nullptr,*Weights=nullptr,*Implementations=nullptr,*Transforms=nullptr,*Group=nullptr,*GroupResult=nullptr;
    const TArray<TSharedPtr<FJsonValue>> *Prompt=nullptr,*Dimensions=nullptr,*Indices=nullptr;
    FString PromptId,Other,Endpoint,RawHash,TileHash;bool Complete=false;
    if(!R->TryGetObjectField(TEXT("execution"),Execution)||!R->TryGetObjectField(TEXT("submission"),Submission)||!R->TryGetObjectField(TEXT("history"),History)||!R->TryGetObjectField(TEXT("workflow"),Workflow)||!R->TryGetObjectField(TEXT("runtime"),Runtime)||
       !(*Execution)->TryGetStringField(TEXT("promptId"),PromptId)||PromptId.IsEmpty()||!(*Submission)->TryGetStringField(TEXT("prompt_id"),Other)||Other!=PromptId||
       !(*Execution)->TryGetStringField(TEXT("status"),Other)||Other!=TEXT("generated-needs-visual-and-3d-review")||!(*Execution)->TryGetStringField(TEXT("endpoint"),Endpoint)||!Match(Endpoint,TEXT("^http://(127\\.0\\.0\\.1|localhost):[0-9]{1,5}$"))||
       !(*History)->TryGetArrayField(TEXT("prompt"),Prompt)||Prompt->Num()<3||(*Prompt)[1]->AsString()!=PromptId||!Same((*Prompt)[2],MakeShared<FJsonValueObject>(*Workflow))||
       !(*History)->TryGetObjectField(TEXT("status"),Status)||!(*Status)->TryGetStringField(TEXT("status_str"),Other)||Other!=TEXT("success")||!(*Status)->TryGetBoolField(TEXT("completed"),Complete)||!Complete||
       !R->TryGetStringField(TEXT("rawSha256"),RawHash)||!Hash(RawHash)||!(*Execution)->TryGetStringField(TEXT("generatedSha256"),Other)||Other!=RawHash||!R->TryGetStringField(TEXT("tileSha256"),TileHash)||!Hash(TileHash)||
       !R->TryGetArrayField(TEXT("dimensions"),Dimensions)||Dimensions->Num()!=2||!R->TryGetArrayField(TEXT("affectedSampleIndices"),Indices)||Indices->IsEmpty()||
       !R->TryGetObjectField(TEXT("transforms"),Transforms)||(*Transforms)->Values.Num()!=5||
       !Evidence->TryGetObjectField(TEXT("materialGroups"),Group)||!(*Group)->TryGetObjectField(TEXT("result"),GroupResult)||!(*GroupResult)->TryGetBoolField(TEXT("sameUpholstery"),Complete)||!Complete)return false;
    double Width=0,Height=0,Blend=0,Clipped=0;FVector Median;
    if(!(*Dimensions)[0]->TryGetNumber(Width)||!(*Dimensions)[1]->TryGetNumber(Height)||Width!=Height||(Width!=256&&Width!=512&&Width!=1024)||
       !(*Transforms)->TryGetStringField(TEXT("colorSpace"),Other)||Other!=TEXT("sRGB-code-values")||!Vec((*Transforms)->TryGetField(TEXT("targetMedian")),Median)||Median.GetMin()<0||Median.GetMax()>1||
       !(*Transforms)->TryGetNumberField(TEXT("edgeBlendPixels"),Blend)||Blend!=16||!(*Transforms)->TryGetNumberField(TEXT("clippedFraction"),Clipped)||!FMath::IsFinite(Clipped)||Clipped<0||Clipped>1||
       !(*Transforms)->TryGetStringField(TEXT("implementationHash"),Other)||!Hash(Other))return false;
    const auto &Samples=Plan->GetArrayField(TEXT("samples"));TSet<int32> Selected;
    for(const auto &I:*Indices){double Index=0;if(!I->TryGetNumber(Index)||!FMath::IsFinite(Index)||Index<0||Index>=Samples.Num()||Index!=FMath::FloorToDouble(Index)||Selected.Contains(int32(Index)))return false;Selected.Add(int32(Index));if(Samples[int32(Index)]->AsObject()->GetStringField(TEXT("kind"))!=TEXT("fabric")||Samples[int32(Index)]->AsObject()->GetNumberField(TEXT("tileScaleMm"))!=Scale)return false;}
    for(int32 I=0;I<Samples.Num();++I)if((Samples[I]->AsObject()->GetStringField(TEXT("kind"))==TEXT("fabric"))!=Selected.Contains(I))return false;
    for(const TCHAR *Key:{TEXT("compilerDisabled"),TEXT("customNodesDisabled"),TEXT("weightsHashedBeforeSubmission")})if(!(*Runtime)->TryGetBoolField(Key,Complete)||!Complete)return false;
    if(!(*Runtime)->TryGetObjectField(TEXT("weights"),Weights)||(*Weights)->Values.Num()!=3||!(*Runtime)->TryGetObjectField(TEXT("implementations"),Implementations)||(*Implementations)->Values.Num()!=3)return false;
    for(const TCHAR *File:{TEXT("comfy_extras/nodes_qwen.py"),TEXT("comfy/ldm/qwen_image21/model.py"),TEXT("comfy/cli_args.py")})if(!(*Implementations)->TryGetStringField(File,Other)||!Hash(Other))return false;
    const TCHAR *Roles[]={TEXT("diffusion"),TEXT("textEncoder"),TEXT("vae")};const TCHAR *Nodes[]={TEXT("1"),TEXT("2"),TEXT("3")};const TCHAR *Keys[]={TEXT("unet_name"),TEXT("clip_name"),TEXT("vae_name")};
    const TCHAR *Names[]={TEXT("qwen_image_2.1_turbo_int8_convrot.safetensors"),TEXT("qwen3vl_8b_w4a8.safetensors"),TEXT("qwen_image_2.1_vae_bf16.safetensors")};
    const TCHAR *Hashes[]={TEXT("8144a0182964aa8403ad6dbc011db837304167d235161b9aabaa8532e967314c"),TEXT("7754425e55e7bea2bfde4dde59a4cc236cb44e5ee9c215ea66ef8d47012824eb"),TEXT("bb21f7473051e1ac368515dd3f2e15cd44d7a11748ee8823e1ddca3e4876b7c9")};
    for(int32 I=0;I<3;++I){const TSharedPtr<FJsonObject> *W=nullptr,*Node=nullptr,*Inputs=nullptr;if(!(*Weights)->TryGetObjectField(Roles[I],W)||(*W)->Values.Num()!=2||!(*W)->TryGetStringField(TEXT("file"),Other)||Other!=Names[I]||!(*W)->TryGetStringField(TEXT("sha256"),Other)||Other!=Hashes[I]||!(*Workflow)->TryGetObjectField(Nodes[I],Node)||!(*Node)->TryGetObjectField(TEXT("inputs"),Inputs)||!(*Inputs)->TryGetStringField(Keys[I],Other)||Other!=Names[I])return false;}
    for(int32 I=0;I<2;++I){const FString File=Directory/(I?TEXT("generated-material-tile.png"):TEXT("generated-material-raw.png"));if(!PngMatches(File,I?TileHash:RawHash,Width,Height))return false;}
    return true;
}
bool DetailMaterial(const FString &Directory,const TSharedPtr<FJsonObject> &Evidence,FAsset &A)
{
    const TSharedPtr<FJsonObject> *D=nullptr,*Maps=nullptr,*Close=nullptr;FString S,HashValue;
    double Version=0;
    if(!Evidence->TryGetObjectField(TEXT("detailMaterial"),D)||(*D)->Values.Num()!=11||
       !(*D)->TryGetNumberField(TEXT("version"),Version)||Version!=1||
       !(*D)->TryGetStringField(TEXT("status"),S)||S!=TEXT("spectrum-conditioned-statistical-estimate-not-measured")||
       !(*D)->TryGetStringField(TEXT("implementationHash"),S)||!Hash(S)||
       !(*D)->TryGetNumberField(TEXT("tiling"),A.DetailTiling)||!FMath::IsFinite(A.DetailTiling)||A.DetailTiling<1||A.DetailTiling>64||
       !(*D)->TryGetNumberField(TEXT("normalStrength"),A.DetailNormalStrength)||!FMath::IsFinite(A.DetailNormalStrength)||A.DetailNormalStrength<0||A.DetailNormalStrength>1||
       !(*D)->TryGetNumberField(TEXT("roughnessStrength"),A.DetailRoughnessStrength)||!FMath::IsFinite(A.DetailRoughnessStrength)||A.DetailRoughnessStrength<0||A.DetailRoughnessStrength>1||
       !Evidence->TryGetObjectField(TEXT("closeupMaterial"),Close)||!(*D)->TryGetObjectField(TEXT("maps"),Maps)||(*Maps)->Values.Num()!=3)return false;
    for(const TCHAR *Key:{TEXT("sourceId"),TEXT("roiPixels")})
        if(!(*D)->HasField(Key)||!(*Close)->HasField(Key)||!FJsonValue::CompareEqual(*(*D)->TryGetField(Key),*(*Close)->TryGetField(Key)))return false;
    if(!(*D)->TryGetStringField(TEXT("sourceSha256"),HashValue)||!Hash(HashValue)||!(*D)->TryGetStringField(TEXT("sourceId"),S)||!(*D)->TryGetStringField(TEXT("sampleSha256"),S)||S!=(*Close)->GetStringField(TEXT("sampleSha256")))return false;
    bool Bound=false;for(const auto &Source:Evidence->GetArrayField(TEXT("sources")))if(Source->AsObject()->GetStringField(TEXT("id"))==(*D)->GetStringField(TEXT("sourceId"))&&Source->AsObject()->GetStringField(TEXT("sha256"))==(*D)->GetStringField(TEXT("sourceSha256")))Bound=true;if(!Bound)return false;
    const TCHAR *Roles[]={TEXT("detailNormal"),TEXT("detailRoughness"),TEXT("detailMask")};
    const TCHAR *Names[]={TEXT("detail-normal.png"),TEXT("detail-roughness.png"),TEXT("detail-mask.png")};
    FString *Paths[]={&A.DetailNormalFile,&A.DetailRoughnessFile,&A.DetailMaskFile};
    for(int32 I=0;I<3;++I)
    {
        const TSharedPtr<FJsonObject> *Map=nullptr;double W=0,H=0;
        if(!(*Maps)->TryGetObjectField(Roles[I],Map)||(*Map)->Values.Num()!=4||!(*Map)->TryGetStringField(TEXT("file"),S)||S!=Names[I]||
           !(*Map)->TryGetStringField(TEXT("sha256"),HashValue)||!Hash(HashValue)||!(*Map)->TryGetNumberField(TEXT("width"),W)||!(*Map)->TryGetNumberField(TEXT("height"),H)||W!=H||(I<2?W!=512:(W!=1024&&W!=2048)))return false;
        const FString File=Directory/Names[I];if(!PngMatches(File,HashValue,W,H))return false;
        *Paths[I]=File;A.TextureHashes.Add(Roles[I],HashValue);
    }
    return true;
}
bool SurfaceEvidence(const FString &Directory, const FProductVariant &Variant,
                     const TSharedPtr<FJsonObject> &Plan)
{
    const TSharedPtr<FJsonObject> *Analysis=nullptr, *Evidence=nullptr, *Geometry=nullptr;
    const TArray<TSharedPtr<FJsonValue>> *Sources=nullptr, *Regions=nullptr, *Details=nullptr, *Samples=nullptr;
    FString Implementation; double Version=0;
    if (!Plan->TryGetObjectField(TEXT("analysis"), Analysis) ||
        !(*Analysis)->TryGetObjectField(TEXT("surfaceEvidence"), Evidence) ||
        !(*Evidence)->TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
        !(*Evidence)->TryGetStringField(TEXT("implementationHash"), Implementation) || !Hash(Implementation) ||
        !(*Evidence)->TryGetArrayField(TEXT("sources"), Sources) || Sources->IsEmpty() || Sources->Num() > 64 ||
        !(*Evidence)->TryGetArrayField(TEXT("regions"), Regions) || Regions->IsEmpty() || Regions->Num() > 16 ||
        !(*Evidence)->TryGetArrayField(TEXT("details"), Details) || Details->Num() > 16 ||
        !(*Evidence)->TryGetObjectField(TEXT("geometry"), Geometry) ||
        !Plan->TryGetArrayField(TEXT("samples"), Samples)) return false;
    TMap<FString,FVector2D> Sizes;
    for (const auto &Value : *Sources)
    {
        const TSharedPtr<FJsonObject> *Source=nullptr; const TArray<TSharedPtr<FJsonValue>> *Pixels=nullptr;
        FString Id, File, Digest; double W=0,H=0; TArray<uint8> Bytes;
        if (!Value || !Value->TryGetObject(Source) || (*Source)->Values.Num()!=4 ||
            !(*Source)->TryGetStringField(TEXT("id"), Id) || !Match(Id,TEXT("^[0-9a-f]{32}$")) || Sizes.Contains(Id) ||
            !Variant.Images.ContainsByPredicate([&](const auto &P){return P.Id==Id;}) ||
            !(*Source)->TryGetStringField(TEXT("file"), File) || File!=TEXT("input-")+Id+TEXT(".bin") ||
            !(*Source)->TryGetStringField(TEXT("sha256"), Digest) || !Hash(Digest) ||
            !(*Source)->TryGetArrayField(TEXT("pixels"), Pixels) || Pixels->Num()!=2 ||
            !(*Pixels)[0]->TryGetNumber(W) || !(*Pixels)[1]->TryGetNumber(H) ||
            !FMath::IsFinite(W) || !FMath::IsFinite(H) || W<1 || H<1 || W>8192 || H>8192 ||
            W!=FMath::FloorToDouble(W) || H!=FMath::FloorToDouble(H) ||
            !DigestMatches(Directory/File,16*1024*1024,Digest)) return false;
        Sizes.Add(Id,FVector2D(W,H));
    }
    auto Box=[&](const TSharedPtr<FJsonObject> &O,const FString &SourceId){
        const TArray<TSharedPtr<FJsonValue>> *R=nullptr; double C[4]={};
        if (!Sizes.Contains(SourceId) || !O->TryGetArrayField(TEXT("roiPixels"),R) || R->Num()!=4) return false;
        for (int32 I=0;I<4;++I) if (!(*R)[I]->TryGetNumber(C[I]) || !FMath::IsFinite(C[I]) || C[I]!=FMath::FloorToDouble(C[I])) return false;
        return C[0]>=0 && C[1]>=0 && C[2]>C[0] && C[3]>C[1] && C[2]<=Sizes[SourceId].X && C[3]<=Sizes[SourceId].Y;
    };
    TSet<FString> RegionIds;
    for (const auto &Value : *Regions)
    {
        const TSharedPtr<FJsonObject> *R=nullptr; FString Id,SourceId,Status; double Index=0;
        if (!Value || !Value->TryGetObject(R) || !(*R)->TryGetStringField(TEXT("id"),Id) || Id.IsEmpty() || RegionIds.Contains(Id) ||
            !(*R)->TryGetStringField(TEXT("sourceId"),SourceId) || !Box(*R,SourceId) ||
            !(*R)->TryGetStringField(TEXT("status"),Status) || Status!=TEXT("verified-observation") ||
            !(*R)->TryGetNumberField(TEXT("sampleIndex"),Index) || !FMath::IsFinite(Index) || Index<0 || Index>=Samples->Num() || Index!=FMath::FloorToDouble(Index)) return false;
        RegionIds.Add(Id);
    }
    const TSharedPtr<FJsonObject> *Closeup=nullptr;
    if (!(*Evidence)->HasTypedField<EJson::Null>(TEXT("closeupMaterial")))
    {
        FString SourceId,SampleHash;
        if (!(*Evidence)->TryGetObjectField(TEXT("closeupMaterial"),Closeup) ||
            !(*Closeup)->TryGetStringField(TEXT("sourceId"),SourceId) || !Box(*Closeup,SourceId) ||
            !(*Closeup)->TryGetStringField(TEXT("sampleSha256"),SampleHash) || !Hash(SampleHash)) return false;
    }
    if(!GeneratedMaterialEvidence(Directory,*Evidence,Plan))return false;
    if((*Evidence)->HasField(TEXT("materialPatches")))
    {
        const TArray<TSharedPtr<FJsonValue>> *Patches=nullptr;if(!(*Evidence)->TryGetArrayField(TEXT("materialPatches"),Patches)||Patches->Num()>8)return false;
        for(const auto &Value:*Patches){const TSharedPtr<FJsonObject> *P=nullptr;FString Id,Digest,Sample,Status;if(!Value->TryGetObject(P)||!(*P)->TryGetStringField(TEXT("sourceId"),Id)||!Box(*P,Id)||!(*P)->TryGetStringField(TEXT("sourceSha256"),Digest)||!Hash(Digest)||!(*P)->TryGetStringField(TEXT("sampleSha256"),Sample)||!Hash(Sample)||!(*P)->TryGetStringField(TEXT("status"),Status)||Status!=TEXT("agent-verified-material-interior"))return false;bool Bound=false;for(const auto &Source:*Sources)if(Source->AsObject()->GetStringField(TEXT("id"))==Id&&Source->AsObject()->GetStringField(TEXT("sha256"))==Digest)Bound=true;if(!Bound)return false;}
    }
    TSharedPtr<FJsonObject> Mesh; const TArray<TSharedPtr<FJsonValue>> *Vertices=nullptr,*Triangles=nullptr;
    if (!ObjectFile(Directory/TEXT("mesh.json"),64*1024*1024,Mesh) ||
        !Mesh->TryGetArrayField(TEXT("vertices"),Vertices) || !Mesh->TryGetArrayField(TEXT("triangles"),Triangles)) return false;
    TSet<FString> DetailIds;
    for (const auto &Value : *Details)
    {
        const TSharedPtr<FJsonObject> *D=nullptr,*Placement=nullptr; FString Id,Type,SourceId,Support,Status;
        const TArray<TSharedPtr<FJsonValue>> *VR=nullptr,*FR=nullptr;
        if (!Value || !Value->TryGetObject(D) || !(*D)->TryGetStringField(TEXT("id"),Id) || Id.IsEmpty() || DetailIds.Contains(Id) ||
            !(*D)->TryGetStringField(TEXT("type"),Type) || Type!=TEXT("electrical-port-plate") ||
            !(*D)->TryGetStringField(TEXT("sourceId"),SourceId) || !Box(*D,SourceId) ||
            !(*D)->TryGetStringField(TEXT("supportSourceId"),Support) || Support==SourceId || !Sizes.Contains(Support) ||
            !(*D)->TryGetStringField(TEXT("status"),Status) ||
            !(*D)->TryGetArrayField(TEXT("meshVertexRange"),VR) || !(*D)->TryGetArrayField(TEXT("meshFaceRange"),FR)) return false;
        DetailIds.Add(Id);
        if (Status==TEXT("unresolved"))
        { if (!VR->IsEmpty() || !FR->IsEmpty() || !(*D)->HasTypedField<EJson::Null>(TEXT("placement"))) return false; continue; }
        FVector Center,Normal,Right,Up,Size; double V0=0,V1=0,F0=0,F1=0;
        if (Status!=TEXT("verified-observation") || !(*D)->TryGetObjectField(TEXT("placement"),Placement) ||
            !Vec((*Placement)->TryGetField(TEXT("center")),Center) || !Vec((*Placement)->TryGetField(TEXT("normal")),Normal) ||
            !Vec((*Placement)->TryGetField(TEXT("right")),Right) || !Vec((*Placement)->TryGetField(TEXT("up")),Up) ||
            !Vec((*Placement)->TryGetField(TEXT("sizeMm")),Size) || Size.GetMin()<=0 || Size.GetMax()>3000 ||
            !FMath::IsNearlyEqual(Normal.Size(),1.,.01) || !FMath::IsNearlyEqual(Right.Size(),1.,.01) || !FMath::IsNearlyEqual(Up.Size(),1.,.01) ||
            FMath::Abs(Normal|Right)>.01 || FMath::Abs(Normal|Up)>.01 || FMath::Abs(Right|Up)>.01 ||
            VR->Num()!=2 || FR->Num()!=2 || !(*VR)[0]->TryGetNumber(V0) || !(*VR)[1]->TryGetNumber(V1) ||
            !(*FR)[0]->TryGetNumber(F0) || !(*FR)[1]->TryGetNumber(F1)) return false;
        for (double N : {V0,V1,F0,F1}) if (!FMath::IsFinite(N) || N!=FMath::FloorToDouble(N)) return false;
        if (V0<0 || V1<=V0 || V1>Vertices->Num() || F0<0 || F1<=F0 || F1>Triangles->Num()/3) return false;
        for (int32 I=int32(F0)*3;I<int32(F1)*3;++I)
        {
            double Index=0; FVector P;
            if (!(*Triangles)[I]->TryGetNumber(Index) || Index<V0 || Index>=V1 || Index!=FMath::FloorToDouble(Index) ||
                !Vec((*Vertices)[int32(Index)],P) || FVector::Distance(P,Center)>Size.Size()+10) return false;
        }
    }
    return true;
}
bool MaterialSynthesis(const TSharedPtr<FJsonObject> &Manifest, const TSharedPtr<FJsonObject> &Recipe,
                       const TSharedPtr<FJsonObject> &Quality, const FString &Directory, const FProductVariant &Variant)
{
    const TSharedPtr<FJsonObject> *Root, *Texture, *Appearance, *RecipeSynth, *QualitySynth, *Plan, *Inputs;
    FString Mode, Id, Digest; bool Projected = true;
    const double ManifestVersion=Manifest->GetNumberField(TEXT("version"));
    const bool Evidenced=ManifestVersion>=10&&ManifestVersion!=13;
    if (!Manifest->TryGetObjectField(TEXT("materialSynthesis"), Root) || (*Root)->Values.Num() != 4 ||
        !(*Root)->TryGetStringField(TEXT("mode"), Mode) || Mode != (Evidenced ? TEXT("photo-evidenced-material-v2") : TEXT("photo-sampled-material-v1")) ||
        !(*Root)->TryGetStringField(TEXT("sourceId"), Id) || !Match(Id, TEXT("^[0-9a-f]{32}$")) ||
        !(*Root)->TryGetStringField(TEXT("sourceSha256"), Digest) || !Hash(Digest) ||
        !(*Root)->TryGetBoolField(TEXT("photoRgbProjected"), Projected) || Projected || Manifest->HasField(TEXT("appearanceFallback")) ||
        !Manifest->TryGetObjectField(TEXT("inputs"), Inputs)) return false;
    const TArray<TSharedPtr<FJsonValue>> *Photos;
    if (!(*Inputs)->TryGetArrayField(TEXT("photos"), Photos)) return false;
    bool Bound = false;
    for (const auto &Photo : *Photos)
    {
        const TSharedPtr<FJsonObject> *P; FString PhotoId, PhotoHash;
        if (Photo && Photo->TryGetObject(P) && (*P)->TryGetStringField(TEXT("id"), PhotoId) &&
            (*P)->TryGetStringField(TEXT("sha256"), PhotoHash) && PhotoId == Id && PhotoHash == Digest) Bound = true;
    }
    if (!Bound || !Recipe->TryGetObjectField(TEXT("texture"), Texture) ||
        !(*Texture)->TryGetObjectField(TEXT("synthesis"), RecipeSynth) ||
        !Quality->TryGetObjectField(TEXT("appearance"), Appearance) ||
        !(*Appearance)->TryGetObjectField(TEXT("synthesis"), QualitySynth) ||
        (*RecipeSynth)->Values.Num() != 7 || (*QualitySynth)->Values.Num() != 7) return false;
    FString Left, Right;
    auto W1 = TJsonWriterFactory<>::Create(&Left), W2 = TJsonWriterFactory<>::Create(&Right);
    if (!FJsonSerializer::Serialize((*RecipeSynth).ToSharedRef(), W1) ||
        !FJsonSerializer::Serialize((*QualitySynth).ToSharedRef(), W2) || Left != Right) return false;
    FString SynthMode, PlanMode, PlanId, PlanDigest, Assignment;
    double Observed, Inferred;
    Projected = true;
    if (!(*RecipeSynth)->TryGetStringField(TEXT("mode"), SynthMode) || SynthMode != Mode ||
        !(*RecipeSynth)->TryGetBoolField(TEXT("photoRgbProjected"), Projected) || Projected ||
        !(*RecipeSynth)->TryGetStringField(TEXT("materialAssignment"), Assignment) ||
        (Evidenced ? Assignment != TEXT("verified-region-and-local-detail") : (Assignment != TEXT("generated-colour-and-photo-materials") && Assignment != TEXT("visible-colour-family-and-nearest-3d-region") && Assignment != TEXT("dominant-material-estimate"))) ||
        !(*RecipeSynth)->HasTypedField<EJson::Array>(TEXT("regions")) ||
        !(*RecipeSynth)->TryGetNumberField(TEXT("observedMaterialTexels"), Observed) || !FMath::IsFinite(Observed) || Observed < 0 || Observed != FMath::FloorToDouble(Observed) ||
        !(*RecipeSynth)->TryGetNumberField(TEXT("inferredMaterialTexels"), Inferred) || !FMath::IsFinite(Inferred) || Inferred < 0 || Inferred != FMath::FloorToDouble(Inferred) ||
        !(*RecipeSynth)->TryGetObjectField(TEXT("plan"), Plan) || (*Plan)->Values.Num() != 8 ||
        !(*Plan)->TryGetStringField(TEXT("mode"), PlanMode) || PlanMode != Mode ||
        !(*Plan)->TryGetStringField(TEXT("sourceId"), PlanId) || PlanId != Id ||
        !(*Plan)->TryGetStringField(TEXT("sourceSha256"), PlanDigest) || PlanDigest != Digest ||
        !(*Plan)->HasTypedField<EJson::Array>(TEXT("rejected")) ||
        !(*Plan)->HasTypedField<EJson::Array>(TEXT("estimated")) ||
        !(*Plan)->HasTypedField<EJson::Object>(TEXT("analysis"))) return false;
    const TArray<TSharedPtr<FJsonValue>> *Dimensions, *Samples;
    if (!(*Plan)->TryGetArrayField(TEXT("sourcePixels"), Dimensions) || Dimensions->Num() != 2 ||
        !(*Plan)->TryGetArrayField(TEXT("samples"), Samples) || Samples->Num() < 1 || Samples->Num() > (Evidenced ? 16 : 4)) return false;
    double Width, Height;
    if (!(*Dimensions)[0]->TryGetNumber(Width) || !(*Dimensions)[1]->TryGetNumber(Height) ||
        !FMath::IsFinite(Width) || !FMath::IsFinite(Height) || Width < 1 || Width > 8192 || Height < 1 || Height > 8192 ||
        Width != FMath::FloorToDouble(Width) || Height != FMath::FloorToDouble(Height)) return false;
    for (const auto &Value : *Samples)
    {
        const TSharedPtr<FJsonObject> *Sample = nullptr; const TArray<TSharedPtr<FJsonValue>> *Crop = nullptr;
        FString Kind, Sha, Status, Note; FVector Rgb; double Scale;
        // The worker may add one provenance note: a colourless wood sample relabelled, or a colour family the
        // analyser left out added back as an estimate (material_synthesis.py).
        int32 Notes = 0;
        if (Value && Value->TryGetObject(Sample))
        {
            if ((*Sample)->HasField(TEXT("relabelled")) && (*Sample)->TryGetStringField(TEXT("relabelled"), Note) &&
                Note == TEXT("colourless-wood-sample-beside-wood-coloured-part"))
                ++Notes;
            if ((*Sample)->HasField(TEXT("added")) && (*Sample)->TryGetStringField(TEXT("added"), Note) &&
                Note == TEXT("colour-family-missing-from-answer"))
                ++Notes;
        }
        if (!Value || !Value->TryGetObject(Sample) || (*Sample)->Values.Num() != 6 + Notes || Notes > 1 ||
            !(*Sample)->TryGetStringField(TEXT("kind"), Kind) ||
            !TArray<FString>{TEXT("fabric"),TEXT("leather"),TEXT("wood"),TEXT("metal"),TEXT("plastic"),TEXT("glass"),TEXT("other")}.Contains(Kind) ||
            !(*Sample)->TryGetArrayField(TEXT("samplePixels"), Crop) || (Crop->Num() != 0 && Crop->Num() != 4) ||
            !(*Sample)->TryGetStringField(TEXT("sampleSha256"), Sha) ||
            !Vec((*Sample)->TryGetField(TEXT("meanRgb")), Rgb) || Rgb.GetMin() < 0 || Rgb.GetMax() > 1 ||
            !(*Sample)->TryGetNumberField(TEXT("tileScaleMm"), Scale) || !FMath::IsFinite(Scale) || Scale < 30 || Scale > 2000 ||
            !(*Sample)->TryGetStringField(TEXT("status"), Status)) return false;
        if (Crop->IsEmpty())
        { if (!Sha.IsEmpty() || Status != TEXT("colour-estimate-insufficient-sample")) return false; }
        else
        {
            double C[4];
            for (int32 I=0; I<4; ++I)
                if (!(*Crop)[I]->TryGetNumber(C[I]) || !FMath::IsFinite(C[I]) || C[I] != FMath::FloorToDouble(C[I])) return false;
            if (!Hash(Sha) || Status != TEXT("observed-interior-sample") || C[0] < 0 || C[1] < 0 ||
                C[2] <= C[0] || C[3] <= C[1] || C[2] > Width || C[3] > Height) return false;
        }
    }
    return !Evidenced || SurfaceEvidence(Directory,Variant,*Plan);
}
bool UpholsteryRecipe(const FString &Directory,const TSharedPtr<FJsonObject> &Manifest,const TSharedPtr<FJsonObject> &Record,const FVector &Size)
{
    TSharedPtr<FJsonObject> Graph;FString Digest,Expected,Reviewer;double Version=0;FVector Envelope;
    if (!Manifest->TryGetStringField(TEXT("geometryRecipeHash"),Expected) ||
        !ObjectFile(Directory/TEXT("upholstery-recipe.json"),1024*1024,Graph,&Digest) || Digest!=Expected ||
        !Graph->TryGetNumberField(TEXT("version"),Version) || Version!=1 ||
        !Graph->TryGetStringField(TEXT("reviewer"),Reviewer) || Reviewer!=TEXT("agent-visual-review") ||
        !Vec(Graph->TryGetField(TEXT("sizeMm")),Envelope) || !Envelope.Equals(Size,.001)) return false;
    const auto Evidence=Record->GetObjectField(TEXT("texture"))->GetObjectField(TEXT("synthesis"))->GetObjectField(TEXT("plan"))->GetObjectField(TEXT("analysis"))->GetObjectField(TEXT("surfaceEvidence"));
    const auto Geometry=Evidence->GetObjectField(TEXT("geometry"));FString EmbeddedHash,Kind;
    const TSharedPtr<FJsonObject> *Embedded=nullptr;
    if (!Geometry->TryGetStringField(TEXT("partRecipeHash"),EmbeddedHash) || EmbeddedHash!=Expected ||
        !Geometry->TryGetStringField(TEXT("finalGeometry"),Kind) || Kind!=TEXT("reviewed-parametric-part-reconstruction") ||
        !Geometry->TryGetObjectField(TEXT("partRecipe"),Embedded)) return false;
    FString A,B;FJsonSerializer::Serialize(Graph.ToSharedRef(),TJsonWriterFactory<>::Create(&A));FJsonSerializer::Serialize((*Embedded).ToSharedRef(),TJsonWriterFactory<>::Create(&B));if(A!=B)return false;
    TMap<FString,FString> Sources;
    for (const auto &S:Evidence->GetArrayField(TEXT("sources"))) Sources.Add(S->AsObject()->GetStringField(TEXT("id")),S->AsObject()->GetStringField(TEXT("sha256")));
    auto Bound=[&](const TSharedPtr<FJsonObject> &O){FString Id,Sha;return O->TryGetStringField(TEXT("sourceId"),Id)&&O->TryGetStringField(TEXT("sourceSha256"),Sha)&&Sources.Contains(Id)&&Sources[Id]==Sha;};
    const TArray<TSharedPtr<FJsonValue>> *Parts=nullptr;
    if (!Graph->TryGetArrayField(TEXT("parts"),Parts) || Parts->IsEmpty() || Parts->Num()>32) return false;
    TSet<FString> Ids;
    for(const auto &Value:*Parts)
    {
        const TSharedPtr<FJsonObject> *P=nullptr;FString Id,Role;FVector Extent,Center;double Radius=0,Rotation=0,Fullness=0;
        const TArray<TSharedPtr<FJsonValue>> *Observations=nullptr,*Seams=nullptr;
        if(!Value->TryGetObject(P)||!(*P)->TryGetStringField(TEXT("id"),Id)||Id.IsEmpty()||Ids.Contains(Id)||
            !(*P)->TryGetStringField(TEXT("role"),Role)||!TArray<FString>{TEXT("seat"),TEXT("back-cushion"),TEXT("arm"),TEXT("base"),TEXT("back-support"),TEXT("leg")}.Contains(Role)||
            !Vec((*P)->TryGetField(TEXT("sizeMm")),Extent)||Extent.GetMin()<2||Extent.GetAbsMax()>Size.GetAbsMax()*2||
            !Vec((*P)->TryGetField(TEXT("centerMm")),Center)||Center.GetAbsMax()>Size.GetAbsMax()*2||
            !(*P)->TryGetNumberField(TEXT("cornerRadiusMm"),Radius)||!FMath::IsFinite(Radius)||Radius<0||Radius>Extent.GetMin()/2||
            !(*P)->TryGetNumberField(TEXT("reclineDegrees"),Rotation)||!FMath::IsFinite(Rotation)||FMath::Abs(Rotation)>45||
            !(*P)->TryGetNumberField(TEXT("fullnessMm"),Fullness)||!FMath::IsFinite(Fullness)||Fullness<0||Fullness>200||
            !(*P)->TryGetArrayField(TEXT("observations"),Observations)||Observations->IsEmpty()||Observations->Num()>16||
            !(*P)->TryGetArrayField(TEXT("seams"),Seams)||Seams->Num()>32)return false;
        Ids.Add(Id);
        for(const auto &O:*Observations){const TSharedPtr<FJsonObject> *Obj=nullptr;if(!O->TryGetObject(Obj)||!Bound(*Obj))return false;}
        if((*P)->HasField(TEXT("deformationLattice")))
        {
            const TSharedPtr<FJsonObject> *L=nullptr;const TArray<TSharedPtr<FJsonValue>> *Rows=nullptr;FString Surface;
            if(!(*P)->TryGetObjectField(TEXT("deformationLattice"),L)||!Bound(*L)||!(*L)->TryGetStringField(TEXT("surface"),Surface)||(Surface!=TEXT("front")&&Surface!=TEXT("top"))||!(*L)->TryGetArrayField(TEXT("offsetsMm"),Rows)||Rows->Num()<3||Rows->Num()>9)return false;
            TArray<TArray<double>> Grid;int32 Columns=0;
            for(int32 I=0;I<Rows->Num();++I){const TArray<TSharedPtr<FJsonValue>> *Row=nullptr;if(!(*Rows)[I]->TryGetArray(Row)||Row->Num()<3||Row->Num()>9||(Columns&&Row->Num()!=Columns))return false;Columns=Row->Num();TArray<double> Values;for(int32 J=0;J<Columns;++J){double X=0;if(!(*Row)[J]->TryGetNumber(X)||!FMath::IsFinite(X)||FMath::Abs(X)>18||((I==0||I==Rows->Num()-1||J==0||J==Columns-1)&&FMath::Abs(X)>1e-6))return false;Values.Add(X);}Grid.Add(Values);}
            for(int32 I=0;I<Grid.Num();++I)for(int32 J=0;J<Columns;++J){if(I&&FMath::Abs(Grid[I][J]-Grid[I-1][J])/(Extent.X/(Grid.Num()-1))>.25)return false;const double Height=Surface==TEXT("front")?Extent.Z:Extent.Y;if(J&&FMath::Abs(Grid[I][J]-Grid[I][J-1])/(Height/(Columns-1))>.25)return false;}
        }
        for(const auto &S:*Seams)
        {
            const TSharedPtr<FJsonObject> *Curve=nullptr;const TArray<TSharedPtr<FJsonValue>> *Points=nullptr;
            FString Surface;double Depth=0,Width=0,Pipe=0,Ridge=0;
            if(!S->TryGetObject(Curve)||!Bound(*Curve)||!(*Curve)->TryGetStringField(TEXT("surface"),Surface)||(Surface!=TEXT("top")&&Surface!=TEXT("front"))||
                !(*Curve)->TryGetArrayField(TEXT("points"),Points)||Points->Num()<2||Points->Num()>64||
                !(*Curve)->TryGetNumberField(TEXT("depthMm"),Depth)||!FMath::IsFinite(Depth)||Depth<0||Depth>6||
                !(*Curve)->TryGetNumberField(TEXT("widthMm"),Width)||!FMath::IsFinite(Width)||Width<.2||Width>15||
                !(*Curve)->TryGetNumberField(TEXT("pipingRadiusMm"),Pipe)||!FMath::IsFinite(Pipe)||Pipe<0||Pipe>1.5)return false;
            if((*Curve)->HasField(TEXT("ridgeMm"))&&(!(*Curve)->TryGetNumberField(TEXT("ridgeMm"),Ridge)||!FMath::IsFinite(Ridge)||Ridge<0||Ridge>3))return false;
            const TCHAR *Keys[]={TEXT("depthProfileMm"),TEXT("widthProfileMm"),TEXT("ridgeProfileMm")};const double Limits[]={6,15,3};
            for(int32 K=0;K<3;++K)if((*Curve)->HasField(Keys[K])){const TArray<TSharedPtr<FJsonValue>> *Profile=nullptr;if(!(*Curve)->TryGetArrayField(Keys[K],Profile)||Profile->Num()<2||Profile->Num()>16)return false;double Previous=-1;for(int32 J=0;J<Profile->Num();++J){const TArray<TSharedPtr<FJsonValue>> *Pair=nullptr;double T=0,X=0;if(!(*Profile)[J]->TryGetArray(Pair)||Pair->Num()!=2||!(*Pair)[0]->TryGetNumber(T)||!(*Pair)[1]->TryGetNumber(X)||!FMath::IsFinite(T)||!FMath::IsFinite(X)||T<=Previous||T<0||T>1||X<(K==1?.2:0)||X>Limits[K]||(J==0&&T!=0)||(J==Profile->Num()-1&&T!=1))return false;Previous=T;}}
            for(const TCHAR *Key:{TEXT("endFadeMm"),TEXT("rollInMm")})if((*Curve)->HasField(Key)){double X=0;if(!(*Curve)->TryGetNumberField(Key,X)||!FMath::IsFinite(X)||X<0||X>(FString(Key)==TEXT("endFadeMm")?80:3))return false;}
            for(const auto &Point:*Points){const TArray<TSharedPtr<FJsonValue>> *XY=nullptr;double X=0,Y=0;if(!Point->TryGetArray(XY)||XY->Num()!=2||!(*XY)[0]->TryGetNumber(X)||!(*XY)[1]->TryGetNumber(Y)||!FMath::IsFinite(X)||!FMath::IsFinite(Y)||FMath::Abs(X)>1||FMath::Abs(Y)>1)return false;}
        }
    }
    return true;
}
bool MultiviewInputs(const FString &Directory, const TSharedPtr<FJsonObject> &O, const FProductVariant &Variant, bool Single = false, bool Fallback = false, bool V8 = false, bool Synth = false, bool Trellis = false)
{
    const TSharedPtr<FJsonObject> *Inputs;
    const TArray<TSharedPtr<FJsonValue>> *Photos, *Geometry, *Texture;
    if (!O->TryGetObjectField(TEXT("inputs"), Inputs) || (*Inputs)->Values.Num() != 3 ||
        !(*Inputs)->TryGetArrayField(TEXT("photos"), Photos) || Photos->Num() < (Single ? 1 : 2) || Photos->Num() > (Single ? 1 : 4) ||
        !(*Inputs)->TryGetArrayField(TEXT("geometryInputIds"), Geometry) || Geometry->Num() != Photos->Num() ||
        !(*Inputs)->TryGetArrayField(Synth ? TEXT("materialObservations") : TEXT("textureContributions"), Texture) || Texture->Num() != Photos->Num()) return false;
    auto FileMatches = [&](const FString &File, const FString &Digest) {
        return DigestMatches(Directory / File, 16 * 1024 * 1024, Digest);
    };
    TSet<FString> Ids, Views, Hashes, GeometryIds, TextureIds;
    TMap<FString, TPair<FString, FString>> Bindings;
    for (const auto &Value : *Photos)
    {
        const TSharedPtr<FJsonObject> *Photo = nullptr, *Assessment = nullptr;
        FString Id, Url, Caption, View, File, Digest, Prepared, PreparedHash;
        if (!Value || !Value->TryGetObject(Photo) || (*Photo)->Values.Num() != 9 ||
            !(*Photo)->TryGetStringField(TEXT("id"), Id) || !Match(Id, TEXT("^[0-9a-f]{32}$")) || Ids.Contains(Id) ||
            !(*Photo)->TryGetStringField(TEXT("url"), Url) || !(*Photo)->TryGetStringField(TEXT("caption"), Caption) ||
            !Variant.Images.ContainsByPredicate([&](const auto &P) { return P.Id == Id && P.Url == Url && P.Caption == Caption; }) ||
            !(*Photo)->TryGetStringField(TEXT("view"), View) || Views.Contains(View) ||
            (View != TEXT("front") && View != TEXT("left") && View != TEXT("back") && View != TEXT("right")) ||
            !(*Photo)->TryGetStringField(TEXT("file"), File) || File != TEXT("input-") + Id + TEXT(".bin") ||
            !(*Photo)->TryGetStringField(TEXT("sha256"), Digest) || Hashes.Contains(Digest) || !FileMatches(File, Digest) ||
            !(*Photo)->TryGetStringField(TEXT("processedFile"), Prepared) || Prepared != TEXT("prepared-") + Id + TEXT(".png") ||
            !(*Photo)->TryGetStringField(TEXT("processedSha256"), PreparedHash) || !FileMatches(Prepared, PreparedHash) ||
            !(*Photo)->TryGetObjectField(TEXT("assessment"), Assessment) || !Assessment || !Assessment->IsValid()) return false;
        for (const FString Key : {TEXT("same_product"), TEXT("same_finish"), TEXT("same_configuration"), TEXT("whole_object")})
        {
            bool Valid = false;
            if (!(*Assessment)->HasTypedField<EJson::Boolean>(Key) || !(*Assessment)->TryGetBoolField(Key, Valid) || !Valid) return false;
        }
        double Confidence; FString AssessedView;
        if (!(*Assessment)->TryGetStringField(TEXT("view"), AssessedView) || AssessedView != View ||
            !(*Assessment)->TryGetNumberField(TEXT("confidence"), Confidence) || Confidence < .9 || Confidence > 1) return false;
        Ids.Add(Id); Views.Add(View); Hashes.Add(Digest); Bindings.Add(Id, {View, Digest});
    }
    if (!Views.Contains(TEXT("front"))) return false;
    for (const auto &Value : *Geometry)
    {
        FString Id;
        if (!Value || !Value->TryGetString(Id) || !Ids.Contains(Id) || GeometryIds.Contains(Id)) return false;
        GeometryIds.Add(Id);
    }
    int32 Contributing = 0;
    for (const auto &Value : *Texture)
    {
        const TSharedPtr<FJsonObject> *Row; FString Id; double Texels;
        if (!Value || !Value->TryGetObject(Row) || (*Row)->Values.Num() != 2 || !(*Row)->TryGetStringField(TEXT("id"), Id) ||
            !Ids.Contains(Id) || TextureIds.Contains(Id) || !(*Row)->TryGetNumberField(TEXT("texels"), Texels) ||
            // Texel counts are bounded by the largest accepted atlas (textureResolution 2048, ADR-035).
            Texels < 0 || Texels > 2048 * 2048 || Texels != FMath::FloorToDouble(Texels)) return false;
        if (Fallback && Texels != 0) return false;
        if (Texels >= 100) ++Contributing;
        TextureIds.Add(Id);
    }
    TSharedPtr<FJsonObject> Recipe, Conditioning; FString Digest, Expected;
    if ((!Fallback && !Synth && Contributing < (Single ? 1 : 2)) || !ObjectFile(Directory / TEXT("recipe.json"), 1024 * 1024, Recipe) ||
        !Recipe->TryGetStringField(TEXT("conditioningHash"), Expected) ||
        !ObjectFile(Directory / TEXT("conditioning.json"), 1024 * 1024, Conditioning, &Digest) || Digest != Expected) return false;
    if (Single)
    {
        TSharedPtr<FJsonObject> Quality;
        if (!ObjectFile(Directory / TEXT("quality.json"), 1024 * 1024, Quality)) return false;
        for (const auto &Record : {O, Recipe, Quality})
        {
            FString Mode, Warning;
            if (!Record->TryGetStringField(TEXT("reconstructionMode"), Mode) || Mode != TEXT("single-view-fallback") ||
                !Record->TryGetStringField(TEXT("warning"), Warning) || Warning != TEXT("1方向の正面写真から生成。背面・側面の形状と材質は推定です。")) return false;
        }
    }
    const TArray<TSharedPtr<FJsonValue>> *Actual;
    if (!Conditioning->TryGetArrayField(TEXT("inputs"), Actual) || Actual->Num() != Photos->Num()) return false;
    FVector Shape;
    if (Trellis)
    {
        // The exact model files of every role that made the shape.
        const TSharedPtr<FJsonObject> *Models; double Form = 0; FString Sha;
        if (!Conditioning->TryGetNumberField(TEXT("version"), Form) || Form != 2 || !Conditioning->TryGetObjectField(TEXT("models"), Models) ||
            (*Models)->Values.Num() != 5) return false;
        for (const auto &Expect : TArray<TPair<FString, FString>>{{TEXT("segmenter"), TEXT("9ab37426bf4de0567af6b5d21b16151357149139362e6e8992021b8ce356a154")}, {TEXT("shape"), TEXT("d01952ad137213f6a868f86b6b877026276f84af5eec23069217475a0bad3a31")},
                                                                  {TEXT("shapeVae"), TEXT("de0cb4949a76c59ee5c091a995a69bcc8c51d5aeda939f0c641a50d2a72341f4")}, {TEXT("shapeVision"), TEXT("5cb785e458de7c460579082418af81f5c62380c181599344bdc60898c63468ee")},
                                                                  {TEXT("textureVae"), TEXT("714e5ebf094a610e12a8e3b5175c18a62f37f6ea4218acb6073644456b73ab0e")}})
            if (!(*Models)->TryGetStringField(Expect.Key, Sha) || Sha != Expect.Value) return false;
    }
    else if (!Vec(Conditioning->TryGetField(TEXT("embeddingShape")), Shape) || Shape != FVector(1, 1370 * Photos->Num(), V8 ? 1024 : 1536)) return false;
    double LatentPositions;
    if (V8 && (!Conditioning->TryGetNumberField(TEXT("latentPositions"), LatentPositions) || LatentPositions != 4096)) return false;
    TSet<FString> ActualIds;
    for (const auto &Value : *Actual)
    {
        const TSharedPtr<FJsonObject> *Row; FString Id, View, Sha;
        if (!Value || !Value->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("id"), Id) || ActualIds.Contains(Id) ||
            !Ids.Contains(Id) || !(*Row)->TryGetStringField(TEXT("view"), View) || Bindings[Id].Key != View ||
            !(*Row)->TryGetStringField(TEXT("sha256"), Sha) || Bindings[Id].Value != Sha) return false;
        ActualIds.Add(Id);
    }
    return true;
}
FString PhotoUseSummary(const FProductVariant &Variant, const FJsonObject &Recipe, const FJsonObject &Quality,
                        const FString &Directory, const FString &ImageHash, FAsset &Asset)
{
    const TArray<TSharedPtr<FJsonValue>> *Rows = nullptr;
    if (!Recipe.TryGetArrayField(TEXT("photos"), Rows) || Rows->IsEmpty() || Rows->Num() > 128)
        return {};
    struct FPhotoUse
    {
        FString Reason, Shape, Thumbnail, ThumbnailHash, Comparison, ComparisonHash;
        bool bComparisonAligned = false;
        bool bFetched = false, bProjected = false, bCamera = false, bMaterial = false;
        bool bAligned = false, bApproximate = false;
    };
    TMap<FString, FPhotoUse> Photos;
    for (const auto &Value : *Rows)
    {
        const TSharedPtr<FJsonObject> *Row;
        FString Id, File;
        if (!Value || !Value->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("id"), Id) ||
            !Variant.Images.ContainsByPredicate([&](const FProductImage &Image) { return Image.Id == Id; }))
            continue;
        auto &Photo = Photos.FindOrAdd(Id);
        (*Row)->TryGetStringField(TEXT("reason"), Photo.Reason);
        Photo.bFetched = (*Row)->TryGetStringField(TEXT("file"), File) && !File.IsEmpty();
        const TSharedPtr<FJsonObject> *Assessment;
        bool bMatches;
        if ((*Row)->TryGetObjectField(TEXT("assessment"), Assessment))
        {
            if ((*Assessment)->TryGetBoolField(TEXT("same_finish"), bMatches) && !bMatches)
                Photo.Reason = TEXT("different-overall-colour");
            else if ((*Assessment)->TryGetBoolField(TEXT("whole_object"), bMatches) && !bMatches)
                Photo.Reason = TEXT("visual-association-or-whole-object-unresolved");
        }
    }
    if (!Recipe.HasField(TEXT("surfaceRebuild")) && Recipe.TryGetArrayField(TEXT("geometryInputIds"), Rows))
        for (const auto &Value : *Rows)
        {
            FString Id;
            if (Value && Value->TryGetString(Id))
                if (auto *Photo = Photos.Find(Id))
                    Photo->Shape = TEXT("形状");
        }
    if (Quality.TryGetArrayField(TEXT("photoThumbnails"), Rows) && Rows->Num() <= 128)
        for (const auto &Value : *Rows)
        {
            const TSharedPtr<FJsonObject> *Row;
            FString Id, Digest;
            if (!Value || !Value->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("id"), Id) ||
                !(*Row)->TryGetStringField(TEXT("sha256"), Digest) || !Match(Id, TEXT("^[0-9a-f]{32}$")) || !Hash(Digest))
                continue;
            auto *Photo = Photos.Find(Id);
            if (!Photo || !Photo->bFetched) continue;
            const FString Path = Directory / (TEXT("review-") + Id + TEXT(".jpg"));
            if (DigestMatches(Path, 64 * 1024, Digest))
            {
                Photo->Thumbnail = Path;
                Photo->ThumbnailHash = Digest;
            }
        }
    if (Quality.TryGetArrayField(TEXT("photoComparisons"), Rows) && Rows->Num() <= 128)
        for (const auto &Value : *Rows)
        {
            const TSharedPtr<FJsonObject> *Row;
            FString Id, Digest;
            bool bAligned = false;
            if (!Value || !Value->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("id"), Id) ||
                !(*Row)->TryGetStringField(TEXT("sha256"), Digest) || !Match(Id, TEXT("^[0-9a-f]{32}$")) || !Hash(Digest) ||
                !(*Row)->TryGetBoolField(TEXT("aligned"), bAligned)) continue;
            auto *Photo = Photos.Find(Id);
            if (!Photo || !Photo->bFetched) continue;
            const FString Path = Directory / (TEXT("compare-") + Id + TEXT(".jpg"));
            if (!DigestMatches(Path, 256 * 1024, Digest)) continue;
            Photo->Comparison = Path;
            Photo->ComparisonHash = Digest;
            Photo->bComparisonAligned = bAligned;
        }
    if (Quality.TryGetArrayField(TEXT("modelViews"), Rows) && Rows->Num() <= 3)
    {
        TSet<FString> SeenViews;
        for (const auto &Value : *Rows)
        {
            const TSharedPtr<FJsonObject> *Row;
            FString View, Digest;
            if (!Value || !Value->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("view"), View) ||
                !(*Row)->TryGetStringField(TEXT("sha256"), Digest) || !Hash(Digest) || SeenViews.Contains(View)) continue;
            const TCHAR *Label = View == TEXT("front") ? TEXT("正面") : View == TEXT("right") ? TEXT("右側面") :
                                 View == TEXT("back") ? TEXT("背面") : nullptr;
            if (!Label) continue;
            const FString Path = Directory / (TEXT("view-") + View + TEXT(".jpg"));
            if (!DigestMatches(Path, 256 * 1024, Digest)) continue;
            SeenViews.Add(View);
            Asset.PhotoUseRows.Add({Label, FString(), FString(), FString(), Path, Digest, false});
        }
    }
    const TSharedPtr<FJsonObject> *Appearance;
    double Total = 0, Aligned = 0;
    bool bProjectionRecorded = false;
    if (Quality.TryGetObjectField(TEXT("appearance"), Appearance))
    {
        for (const TCHAR *Key : {TEXT("contributions"), TEXT("extraContributions"), TEXT("cameras")})
            if ((*Appearance)->TryGetArrayField(Key, Rows))
                for (const auto &Value : *Rows)
                {
                    const TSharedPtr<FJsonObject> *Row;
                    FString Id;
                    if (!Value || !Value->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("id"), Id))
                        continue;
                    auto *Photo = Photos.Find(Id);
                    if (!Photo) continue;
                    double Texels;
                    bool bAccepted;
                    if ((*Row)->TryGetNumberField(TEXT("texels"), Texels) && Texels > 0)
                        Photo->bProjected = true;
                    if ((*Row)->TryGetBoolField(TEXT("accepted"), bAccepted))
                    {
                        Photo->bCamera |= bAccepted;
                        if (!bAccepted && Photo->Reason.IsEmpty())
                            (*Row)->TryGetStringField(TEXT("reason"), Photo->Reason);
                    }
                }
        const TSharedPtr<FJsonObject> *Synthesis, *Plan;
        FString SourceId;
        if ((*Appearance)->TryGetObjectField(TEXT("synthesis"), Synthesis) &&
            (*Synthesis)->TryGetObjectField(TEXT("plan"), Plan) &&
            (*Plan)->TryGetStringField(TEXT("sourceId"), SourceId))
        {
            const TArray<TSharedPtr<FJsonValue>> *Samples;
            if ((*Plan)->TryGetArrayField(TEXT("samples"), Samples))
                for (const auto &Value : *Samples)
                {
                    const TSharedPtr<FJsonObject> *Sample;
                    const TArray<TSharedPtr<FJsonValue>> *Pixels;
                    if (Value && Value->TryGetObject(Sample) && (*Sample)->TryGetArrayField(TEXT("samplePixels"), Pixels) && !Pixels->IsEmpty())
                        if (auto *Photo = Photos.Find(SourceId))
                            Photo->bMaterial = true;
                }
        }
        const TSharedPtr<FJsonObject> *Projection;
        if ((*Appearance)->TryGetObjectField(TEXT("photoProjection"), Projection) &&
            (*Projection)->TryGetNumberField(TEXT("validTexels"), Total) &&
            (*Projection)->TryGetNumberField(TEXT("alignedTexels"), Aligned) &&
            (*Projection)->TryGetArrayField(TEXT("photos"), Rows) && Rows->Num() <= 128)
        {
            bProjectionRecorded = Total > 0 && Total <= 2048 * 2048 && Aligned >= 0 && Aligned <= Total;
            if (bProjectionRecorded)
                for (const auto &Value : *Rows)
                {
                    const TSharedPtr<FJsonObject> *Row;
                    FString Id;
                    double Direct, Approximate;
                    if (Value && Value->TryGetObject(Row) &&
                        (*Row)->TryGetStringField(TEXT("id"), Id) &&
                        (*Row)->TryGetNumberField(TEXT("alignedTexels"), Direct) &&
                        (*Row)->TryGetNumberField(TEXT("approximateTexels"), Approximate))
                        if (auto *Photo = Photos.Find(Id))
                        {
                            Photo->bAligned = Direct > 0 && Direct <= Aligned;
                            Photo->bApproximate = Approximate > 0 && Approximate <= Total;
                        }
                }
        }
    }
    TArray<FString> Used;
    TMap<FString, TArray<FString>> Unused;
    int32 Fetched = 0;
    for (int32 Index = 0; Index < Variant.Images.Num(); ++Index)
    {
        const auto *Photo = Photos.Find(Variant.Images[Index].Id);
        if (!Photo) continue;
        Fetched += Photo->bFetched ? 1 : 0;
        const FString Number = FString::Printf(TEXT("写真%d"), Index + 1);
        FString RowLabel;
        if (!Photo->Shape.IsEmpty() || Photo->bProjected || Photo->bCamera || Photo->bMaterial || Photo->bAligned || Photo->bApproximate)
        {
            TArray<FString> Roles;
            if (!Photo->Shape.IsEmpty()) Roles.Add(Photo->Shape);
            if (Photo->bMaterial) Roles.Add(TEXT("素材採取"));
            if (Photo->bAligned) Roles.Add(TEXT("位置合わせ済みの表面投影"));
            if (Photo->bApproximate) Roles.Add(TEXT("近似投影"));
            if (Photo->bCamera && !Photo->bAligned)
                Roles.Add(bProjectionRecorded ? TEXT("角度照合のみ") : TEXT("角度照合・表面への反映範囲は未記録"));
            if (!bProjectionRecorded && Photo->bProjected && !Photo->bCamera) Roles.Add(TEXT("表面に使用・位置合わせ未確認"));
            RowLabel = Number + TEXT("：") + FString::Join(Roles, TEXT("・"));
            Used.Add(RowLabel);
        }
        else
        {
            const FString &Reason = Photo->Reason;
            FString Label = TEXT("表面への反映を確認できず");
            if (Reason == TEXT("duplicate-photo")) Label = TEXT("同一画像");
            else if (Reason == TEXT("enough-photos-assessed")) Label = TEXT("判定枚数の上限");
            else if (Reason == TEXT("different-variant-caption") || Reason == TEXT("different-overall-colour")) Label = TEXT("色・仕様が一致しない");
            else if (Reason == TEXT("old-or-other-configuration-or-detail") || Reason == TEXT("different-configuration-caption")) Label = TEXT("別仕様・接写などの掲載情報");
            else if (Reason == TEXT("visual-association-or-whole-object-unresolved")) Label = TEXT("同じ家具の全体写真と確認できず");
            else if (Reason.Contains(TEXT("alignment")) || Reason.Contains(TEXT("silhouette"))) Label = TEXT("形と写真の角度が一致しない");
            Unused.FindOrAdd(Label).Add(FString::FromInt(Index + 1));
            RowLabel = Number + TEXT("：") + Label;
        }
        FString Path = Photo->Thumbnail, Digest = Photo->ThumbnailHash;
        if (Path.IsEmpty() && Photo->bFetched && Variant.Images[Index].Url == Variant.ImageUrl && Hash(ImageHash))
        { Path = Directory / TEXT("source-image.bin"); Digest = ImageHash; }
        if (!Path.IsEmpty() || !Photo->Comparison.IsEmpty())
            Asset.PhotoUseRows.Add({RowLabel, Path, Digest, Variant.Images[Index].Id, Photo->Comparison,
                                   Photo->ComparisonHash, Photo->bComparisonAligned});
    }
    FString Result = FString::Printf(TEXT("写真の利用結果（%d / %d枚を取得）"), Fetched, Photos.Num());
    if (!Used.IsEmpty()) Result += TEXT("\n") + FString::Join(Used, TEXT("\n"));
    Unused.KeySort(TLess<FString>());
    for (const auto &Group : Unused)
        Result += TEXT("\n写真 ") + FString::Join(Group.Value, TEXT("、")) + TEXT("：") + Group.Key;
    if (bProjectionRecorded)
        Result += FString::Printf(TEXT("\n位置合わせ後の投影は、表面テクスチャの有効領域の%.0f%%です。"), 100.0 * Aligned / Total);
    if (Used.Num() > 0)
        Result += TEXT("\n写真で見えない輪郭・奥側の形、粗さや微細な凹凸は生成結果からの推定を含みます。");
    return Result;
}
bool ManifestUncached(const FString &Directory, const FString &ExpectedId, const FString &ExpectedHash, FAsset &A,
              FString &Error)
{
    // The log names the check that refused the model, so a rejected generation can be explained.
    auto Fail = [&](int32 Line = __builtin_LINE()) {
        UE_LOG(LogTemp, Warning, TEXT("Generated model rejected by LocalModels.cpp:%d (%s)"), Line, *Directory);
        Error = TEXT("生成試作の証拠または形状が欠けているか、内容が変更されています。現在の部屋は保持しました。");
        return false;
    };
    TSharedPtr<FJsonObject> O;
    FString Digest;
    if (!ObjectFile(Directory / TEXT("manifest.json"), 1024 * 1024, O, &Digest) ||
        (!ExpectedHash.IsEmpty() && Digest != ExpectedHash))
        return Fail();
    FString Format, Quality, Coordinates, Variant, ImageUrl, ImageHash, Checkpoint, Time, Candidate;
    double Version = 0;
    O->TryGetNumberField(TEXT("version"), Version);
    const bool Parametric = Version == 11 || Version == 12;
    const bool Trellis = Version == 13; // ADR-043: TRELLIS.2 shape with its relief in the normal map
    const bool Synth = Version == 9 || Version == 10 || Parametric || Trellis;
    const TSharedPtr<FJsonObject> *DeclaredGenerator; FString DeclaredName;
    const bool QualityShape = Version == 8 || (Synth && O->TryGetObjectField(TEXT("generator"), DeclaredGenerator) &&
        (*DeclaredGenerator)->TryGetStringField(TEXT("name"), DeclaredName) && DeclaredName == TEXT("Hunyuan3D-2.1"));
    const TSharedPtr<FJsonObject> *Source = nullptr;
    const TArray<TSharedPtr<FJsonValue>> *Parts = nullptr, *Inferred = nullptr;
    if (!O->TryGetStringField(TEXT("format"), Format) || Format != TEXT("yohaku-generated-study") ||
        !O->TryGetNumberField(TEXT("version"), Version) || (Version != 1 && Version != 2 && Version != 3 && Version != 4 && Version != 5 && Version != 6 && Version != 7 && Version != 8 && !Synth) ||
        O->Values.Num() != (Synth ? 28 + (O->HasField(TEXT("dimensionFit")) ? 1 : 0) : Version == 1 ? 20 : Version == 2 ? 24 : Version == 3 ? 23 : Version == 5 ? 27 : Version == 6 ? 28 : Version == 7 ? (O->HasField(TEXT("dimensionFit")) ? 29 : 28) : Version == 8 ? (27 + (O->HasField(TEXT("dimensionFit")) ? 1 : 0) + (O->HasField(TEXT("appearanceFallback")) ? 1 : 0)) : 25) || !O->TryGetStringField(TEXT("id"), A.Id) || !AssetId(A.Id) ||
        (!ExpectedId.IsEmpty() && A.Id != ExpectedId) || !O->TryGetStringField(TEXT("name"), A.Name) ||
        A.Name.Len() > 800 || !O->TryGetStringField(TEXT("meshHash"), A.MeshHash) || !Hash(A.MeshHash) ||
        !O->TryGetStringField(TEXT("candidateId"), Candidate) || !O->TryGetStringField(TEXT("imageHash"), ImageHash) ||
        !Hash(ImageHash) || (Version != 3 && (!O->TryGetStringField(Parametric ? TEXT("geometryRecipeHash") : TEXT("checkpointHash"), Checkpoint) || !Hash(Checkpoint))) ||
        !O->TryGetStringField(TEXT("generatedAt"), Time) ||
        !O->TryGetStringField(TEXT("dimensionStatus"), A.DimensionStatus) ||
        A.DimensionStatus != ((Version == 6 || ((Version == 7 || Version == 8 || Synth) && O->HasField(TEXT("dimensionFit")))) ? TEXT("partial-height-estimated") : TEXT("single-source-unverified")) ||
        !O->TryGetStringField(TEXT("materialStatus"), A.MaterialStatus) ||
        A.MaterialStatus != (Version == 1 ? TEXT("not-generated") : TEXT("generated-pbr-estimated")) ||
        !O->TryGetStringField(TEXT("qualityStatus"), Quality) || Quality != TEXT("unadopted-study") ||
        !O->TryGetStringField(TEXT("coordinates"), Coordinates) ||
        Coordinates != TEXT("mm-x-depth-height-centered-floor") || !O->TryGetObjectField(TEXT("source"), Source) ||
        !O->TryGetStringField(TEXT("variantId"), Variant) || !O->TryGetStringField(TEXT("imageUrl"), ImageUrl) ||
        !Vec(O->TryGetField(TEXT("sizeMm")), A.Size) || !O->TryGetArrayField(TEXT("parts"), Parts) ||
        Parts->IsEmpty() || Parts->Num() > 2048 || !O->TryGetArrayField(TEXT("inferred"), Inferred) ||
        (Version == 1 ? Inferred->Num() != 3 : Inferred->Num() < 3 || Inferred->Num() > 8))
        return Fail();
    FGuid CandidateId;
    FDateTime Date;
    FProductSource Product;
    if (!FGuid::Parse(Candidate, CandidateId) || !CandidateId.IsValid() || !Time.EndsWith(TEXT("Z")) ||
        !FDateTime::ParseIso8601(*Time, Date) || !DecodeProduct(*Source, Product) ||
        (!(Version == 6 || ((Version == 7 || Version == 8 || Synth) && O->HasField(TEXT("dimensionFit"))) ) && !A.Size.Equals(FVector(Product.WidthMm, Product.DepthMm, Product.HeightMm), .001)))
        return Fail();
    bool SingleMode=Version==5 || Version==7 || Version==8;
    if (Synth)
    {
        FString Mode, Warning;
        if (!O->TryGetStringField(TEXT("reconstructionMode"), Mode) ||
            (Mode != TEXT("single-view-fallback") && Mode != TEXT("multiview")) ||
            !O->TryGetStringField(TEXT("warning"), Warning)) return Fail();
        SingleMode = Mode == TEXT("single-view-fallback");
        if ((QualityShape && !SingleMode) || Warning != (SingleMode ? TEXT("1方向の正面写真から生成。背面・側面の形状と材質は推定です。") : TEXT(""))) return Fail();
        for (const auto *File : {TEXT("recipe.json"), TEXT("quality.json")})
        {
            TSharedPtr<FJsonObject> Record; FString OtherMode, OtherWarning;
            if (!ObjectFile(Directory / File, 1024*1024, Record) ||
                !Record->TryGetStringField(TEXT("reconstructionMode"), OtherMode) || OtherMode != Mode ||
                !Record->TryGetStringField(TEXT("warning"), OtherWarning) || OtherWarning != Warning) return Fail();
        }
    }
    FString FitSerialized;
    if(Version==6 || ((Version==7 || Version==8 || Synth) && O->HasField(TEXT("dimensionFit"))))
    {
        const TSharedPtr<FJsonObject> *Fit;FString Mode,Warning;
        if(!O->TryGetObjectField(TEXT("dimensionFit"),Fit)||!ValidateDimensionFit(*Fit,Product,A.Size,&FitSerialized)||
           !O->TryGetStringField(TEXT("reconstructionMode"),Mode)||(Mode!=TEXT("single-view-fallback")&&Mode!=TEXT("multiview"))||
           !O->TryGetStringField(TEXT("warning"),Warning)||!A.Name.Contains(TEXT("全高推定")))return Fail();
        SingleMode=Mode==TEXT("single-view-fallback");
        if ((Version==7 || Version==8) && !SingleMode) return Fail();
        if(Warning!=(SingleMode?TEXT("1方向の正面写真から生成。背面・側面の形状と材質は推定です。"):TEXT("")))return Fail();
        for(const auto *File:{TEXT("recipe.json"),TEXT("quality.json")})
        {
            TSharedPtr<FJsonObject> Record;const TSharedPtr<FJsonObject> *RecordFit;FString Serialized;
            if(!ObjectFile(Directory/File,1024*1024,Record)||!Record->TryGetObjectField(TEXT("dimensionFit"),RecordFit)||
               !ValidateDimensionFit(*RecordFit,Product,A.Size,&Serialized)||Serialized!=FitSerialized)return Fail();
        }
    }
    const auto *V =
        Product.Variants.FindByPredicate([&](const auto &P) { return P.Id == Variant && P.ImageUrl == ImageUrl; });
    if (!V || ImageUrl.IsEmpty())
        return Fail();
    if ((Version == 1 && !A.Id.StartsWith(TEXT("study-hy3d-"))) ||
        (Version == 2 && !A.Id.StartsWith(TEXT("study-triposr-"))) ||
        (Version == 3 && !A.Id.StartsWith(TEXT("study-analytic-"))) || (Version >= 4 && !A.Id.StartsWith(TEXT("study-mv-"))))
        return Fail();
    if (Version == 1)
    {
        const TSharedPtr<FJsonObject> *Settings = nullptr;
        double Steps, Seed, Octree, Grid, TargetFaces;
        if (!O->TryGetObjectField(TEXT("settings"), Settings) || (*Settings)->Values.Num() != 5 ||
            !(*Settings)->TryGetNumberField(TEXT("steps"), Steps) || Steps != 20 ||
            !(*Settings)->TryGetNumberField(TEXT("seed"), Seed) || !FMath::IsFinite(Seed) || Seed < 0 ||
            Seed > 2147483647 || Seed != FMath::FloorToDouble(Seed) ||
            !(*Settings)->TryGetNumberField(TEXT("octree"), Octree) || Octree != 256 ||
            !(*Settings)->TryGetNumberField(TEXT("collisionGrid"), Grid) || Grid != 16 ||
            !(*Settings)->TryGetNumberField(TEXT("meshTargetFaces"), TargetFaces) || TargetFaces != 50000)
            return Fail();
    }
    else
    {
        const TSharedPtr<FJsonObject> *Generator = nullptr, *Settings = nullptr, *Materials = nullptr;
        FString Name, Revision, ModelRevision, RecipeHash, QualityHash;
        double Resolution, Seed, Faces, Leaves, TextureResolution;
        FString MaterialProfile;
        if (Version == 3)
        {
            FString Profile;
            double RecipeRevision;
            const FString ExpectedProfile = AnalyticProfile(Product, *V);
            if (ExpectedProfile.IsEmpty() || (ExpectedProfile == TEXT("greeniche-av1200-walnut-photo-v1") &&
                ImageHash != TEXT("e0a63d86f96e4c3df33e63d56b09b989a9eee1c82408acf0d99d6b14a5f74736")) ||
                (ExpectedProfile == TEXT("owned-dining-table-photo-v1") &&
                ImageHash != TEXT("bcf7af71f1f1296728361362291bf4c761f30c8730c4bf39c6f8e480dc281051")) ||
                !O->TryGetObjectField(TEXT("generator"), Generator) ||
                (*Generator)->Values.Num() != 2 || !(*Generator)->TryGetStringField(TEXT("name"), Name) ||
                Name != TEXT("PhotoGuidedAnalytic") || !(*Generator)->TryGetStringField(TEXT("sourceRevision"), Revision) ||
                Revision != ExpectedProfile || !O->TryGetObjectField(TEXT("settings"), Settings) ||
                (*Settings)->Values.Num() != 3 || !(*Settings)->TryGetStringField(TEXT("profile"), Profile) ||
                Profile != Revision || !(*Settings)->TryGetNumberField(TEXT("revision"), RecipeRevision) || RecipeRevision != 1 ||
                !(*Settings)->TryGetNumberField(TEXT("textureResolution"), TextureResolution) || TextureResolution != 1024 ||
                !O->TryGetStringField(TEXT("recipeHash"), RecipeHash) || !Hash(RecipeHash) ||
                !O->TryGetStringField(TEXT("qualityHash"), QualityHash) || !Hash(QualityHash))
                return Fail();
        }
        else
        {
        if (!O->TryGetObjectField(TEXT("generator"), Generator) || (*Generator)->Values.Num() != 3 ||
            !(*Generator)->TryGetStringField(TEXT("name"), Name) || Name != (Parametric ? TEXT("Photo-reviewed-upholstery-v1") : Trellis ? TEXT("TRELLIS.2") : QualityShape ? TEXT("Hunyuan3D-2.1") : Version >= 4 ? TEXT("Hunyuan3D-2mv") : TEXT("TripoSR")) ||
            !(*Generator)->TryGetStringField(TEXT("sourceRevision"), Revision) ||
            (Parametric ? !Hash(Revision) : Revision != (Version >= 4 ? TEXT("b5cc8830279eae909a59de030af1e50761c36751") : TEXT("107cefdc244c39106fa830359024f6a2f1c78871"))) ||
            !(*Generator)->TryGetStringField(TEXT("checkpointRevision"), ModelRevision) ||
            ModelRevision != (Parametric ? TEXT("not-applicable") : Trellis ? TEXT("430a9d09b2416687018c8fe8edced2ad4858a439") : QualityShape ? TEXT("0b94677654c57bb9a6b6845cd7b704ccf551d327") : Version >= 4 ? TEXT("3a761b539b29fe4ff64714813aa9560fd66f5de0") : TEXT("5b521936b01fbe1890f6f9baed0254ab6351c04a")) ||
            (!Parametric && Checkpoint != (Trellis ? TEXT("d01952ad137213f6a868f86b6b877026276f84af5eec23069217475a0bad3a31") : QualityShape ? TEXT("6b519fc7242f78e9b5f47ea4d55668fe3d944a2d27332f4ca68d29a6ff603f5e") : Version >= 4 ? TEXT("d36f5881bcdc56726b73e517cd444c13c60732431622da7268145355c8d38e9c") : TEXT("429e2c6b22a0923967459de24d67f05962b235f79cde6b032aa7ed2ffcd970ee"))) ||
            !O->TryGetStringField(TEXT("recipeHash"), RecipeHash) || !Hash(RecipeHash) ||
            !O->TryGetStringField(TEXT("qualityHash"), QualityHash) || !Hash(QualityHash) ||
            !O->TryGetObjectField(TEXT("settings"), Settings) || (*Settings)->Values.Num() != 6 ||
            !(*Settings)->TryGetNumberField(TEXT("resolution"), Resolution) ||
            (Parametric ? Resolution != 0 : Trellis ? Resolution != 512 : QualityShape ? Resolution != 256 : (Resolution != 128 && Resolution != 192 && Resolution != 256)) ||
            !(*Settings)->TryGetNumberField(TEXT("seed"), Seed) || !FMath::IsFinite(Seed) || Seed < 0 || Seed > 2147483647 ||
            Seed != FMath::FloorToDouble(Seed) || !(*Settings)->TryGetNumberField(TEXT("meshTargetFaces"), Faces) ||
            Faces != 50000 || !(*Settings)->TryGetNumberField(TEXT("collisionLeaves"), Leaves) || Leaves != 256 ||
            !(*Settings)->TryGetNumberField(TEXT("textureResolution"), TextureResolution) ||
            (QualityShape ? TextureResolution != 1024 : Trellis ? TextureResolution != 2048 : (TextureResolution != 1024 && TextureResolution != 2048)) ||
            !(*Settings)->TryGetStringField(TEXT("materialProfile"), MaterialProfile) ||
            (Synth ? MaterialProfile != (Version >= 10 && !Trellis ? TEXT("photo-evidenced-material-v2") : TEXT("photo-sampled-material-v1")) : Version >= 4 ? MaterialProfile != TEXT("multiview-projection") : (MaterialProfile != TEXT("estimated") && MaterialProfile != TEXT("fabric-metal"))))
            return Fail();
        }
        if (Version >= 4 && !MultiviewInputs(Directory, O, *V, SingleMode, Version == 7 || (Version == 8 && O->HasField(TEXT("appearanceFallback"))), QualityShape, Synth, Trellis)) return Fail();
        if (!O->TryGetObjectField(TEXT("materials"), Materials) || (*Materials)->Values.Num() != 4)
            return Fail();
        for (const auto &Entry : TArray<TPair<FString, FString *>>{{TEXT("baseColor"), &A.BaseColorFile},
                                                                   {TEXT("normal"), &A.NormalFile},
                                                                   {TEXT("roughness"), &A.RoughnessFile},
                                                                   {TEXT("metallic"), &A.MetallicFile}})
        {
            const TSharedPtr<FJsonObject> *Map = nullptr;
            FString File, MapHash;
            double Width, Height;
            const FString ExpectedFile =
                Entry.Key == TEXT("baseColor") ? TEXT("base-color.png") : Entry.Key + TEXT(".png");
            if (!(*Materials)->TryGetObjectField(Entry.Key, Map) || (*Map)->Values.Num() != 4 ||
                !(*Map)->TryGetStringField(TEXT("file"), File) || File != ExpectedFile ||
                !(*Map)->TryGetStringField(TEXT("sha256"), MapHash) || !Hash(MapHash) ||
                !(*Map)->TryGetNumberField(TEXT("width"), Width) || Width != TextureResolution ||
                !(*Map)->TryGetNumberField(TEXT("height"), Height) || Height != TextureResolution)
                return Fail();
            const FString Path = Directory / File;
            if (!DigestMatches(Path, 16 * 1024 * 1024, MapHash))
                return Fail();
            *Entry.Value = Path;
            A.TextureHashes.Add(Entry.Key, MapHash);
        }
        TSharedPtr<FJsonObject> Record, VerifiedRecipe;
        FString RecordHash;
        if (!ObjectFile(Directory / TEXT("recipe.json"), 1024 * 1024, VerifiedRecipe, &RecordHash) ||
            RecordHash != RecipeHash ||
            !ObjectFile(Directory / TEXT("quality.json"), 1024 * 1024, Record, &RecordHash) ||
            RecordHash != QualityHash)
            return Fail();
        if (Version == 8 || Synth)
        {
            TSharedPtr<FJsonObject> Recipe;
            const TSharedPtr<FJsonObject> *Geometry;
            FString RecipeGenerator, RecipeCheckpoint, GeometryGenerator;
            if (!ObjectFile(Directory / TEXT("recipe.json"), 1024 * 1024, Recipe) ||
                !Recipe->TryGetStringField(TEXT("generator"), RecipeGenerator) || RecipeGenerator != Name ||
                !Recipe->TryGetStringField(Parametric ? TEXT("geometryRecipeHash") : TEXT("checkpointHash"), RecipeCheckpoint) || RecipeCheckpoint != Checkpoint ||
                !Record->TryGetObjectField(TEXT("geometry"), Geometry) ||
                !(*Geometry)->TryGetStringField(TEXT("generator"), GeometryGenerator) || GeometryGenerator != Name) return Fail();
        }
        if (Synth)
        {
            TSharedPtr<FJsonObject> Recipe;
            if (!A.Name.Contains(TEXT("写真由来の素材生成")) ||
                !ObjectFile(Directory / TEXT("recipe.json"), 1024*1024, Recipe) ||
                !MaterialSynthesis(O, Recipe, Record, Directory, *V) || (Parametric&&!UpholsteryRecipe(Directory,O,Recipe,A.Size))) return Fail();
            if(Version==12&&!DetailMaterial(Directory,Recipe->GetObjectField(TEXT("texture"))->GetObjectField(TEXT("synthesis"))->GetObjectField(TEXT("plan"))->GetObjectField(TEXT("analysis"))->GetObjectField(TEXT("surfaceEvidence")),A))return Fail();
        }
        A.PhotoUseSummary = PhotoUseSummary(*V, *VerifiedRecipe, *Record, Directory, ImageHash, A);
        A.bSurfaceRebuildSupported = Version == 13;
        FString RecordStatus;
        if (!Record->TryGetStringField(TEXT("status"), RecordStatus) || RecordStatus != TEXT("unadopted-study"))
            return Fail();
        A.QualityFile = Directory / TEXT("quality.json");
        const TSharedPtr<FJsonObject> *DimensionRecord = nullptr;
        const TSharedPtr<FJsonObject> *OfficialRecord = nullptr;
        if (Record->TryGetObjectField(TEXT("dimensions"), DimensionRecord) &&
            (*DimensionRecord)->TryGetObjectField(TEXT("officialResearch"), OfficialRecord))
        {
            FString Summary;
            if (!(*OfficialRecord)->TryGetStringField(TEXT("summary"), Summary) || Summary.Len() > 1000)
                return Fail();
            A.QualitySummary = Summary;
        }
        if (Synth && !A.QualitySummary.Contains(TEXT("写真から素材"))) return Fail();
        if (Version == 7 || (Version == 8 && O->HasField(TEXT("appearanceFallback"))))
        {
            const TSharedPtr<FJsonObject> *Fallback, *Texture, *RecipeFallback, *Appearance, *QualityFallback;
            TSharedPtr<FJsonObject> Recipe;
            double Fraction, RecipeFraction, QualityFraction; FVector Rgb, RecipeRgb, QualityRgb;
            if (!A.Name.Contains(TEXT("表面色推定")) ||
                !A.QualitySummary.Contains(TEXT("写真の貼付位置は未確認のため、表面色は掲載写真の前景から推定しています。")) ||
                !O->TryGetObjectField(TEXT("appearanceFallback"), Fallback) || !AppearanceFallback(*Fallback, Fraction, Rgb) ||
                !ObjectFile(Directory / TEXT("recipe.json"), 1024 * 1024, Recipe) ||
                !Recipe->TryGetObjectField(TEXT("texture"), Texture) || !(*Texture)->TryGetObjectField(TEXT("fallback"), RecipeFallback) ||
                !AppearanceFallback(*RecipeFallback, RecipeFraction, RecipeRgb) ||
                !Record->TryGetObjectField(TEXT("appearance"), Appearance) || !(*Appearance)->TryGetObjectField(TEXT("fallback"), QualityFallback) ||
                !AppearanceFallback(*QualityFallback, QualityFraction, QualityRgb) ||
                Fraction != RecipeFraction || Fraction != QualityFraction || Rgb != RecipeRgb || Rgb != QualityRgb) return Fail();
        }
        if (SingleMode && (!A.QualitySummary.Contains(TEXT("1方向の正面写真から生成。背面・側面の形状と材質は推定です。")) ||
            !A.Name.Contains(TEXT("1方向生成（背面・側面は推定）")) ||
            !Inferred->ContainsByPredicate([](const auto &Value) { FString S; return Value && Value->TryGetString(S) && S == TEXT("single-image-shape"); }) ||
            Inferred->ContainsByPredicate([](const auto &Value) { FString S; return Value && Value->TryGetString(S) && S == TEXT("multi-image-shape"); }))) return Fail();
    }
    TSet<FString> Labels;
    for (auto I : *Inferred)
    {
        FString S;
        if (!I->TryGetString(S) ||
            (S != TEXT("back-and-hidden-surfaces") && S != TEXT("front-direction") && S != TEXT("single-image-shape") && !((Version == 6 || Version == 7 || ((Version == 8 || Synth) && O->HasField(TEXT("dimensionFit")))) && S == TEXT("estimated-total-height")) && !(Version >= 4 && S == TEXT("multi-image-shape")) &&
             (Version == 1 ||
              (S != TEXT("roughness") && S != TEXT("metallic-zones") && S != TEXT("microsurface-normal") &&
               (Version != 3 || (S != TEXT("component-dimensions") && S != TEXT("photo-derived-grain")))))) ||
            Labels.Contains(S))
            return Fail();
        Labels.Add(S);
    }
    if ((Version == 8 || Synth) && O->HasField(TEXT("dimensionFit")) && !Labels.Contains(TEXT("estimated-total-height"))) return Fail();
    A.Parts.Reset();
    for (auto Value : *Parts)
    {
        const TSharedPtr<FJsonObject> *P = nullptr;
        FCollisionBox B;
        if (!Value->TryGetObject(P) || (*P)->Values.Num() != 2 || !Vec((*P)->TryGetField(TEXT("center")), B.Center) ||
            !Vec((*P)->TryGetField(TEXT("size")), B.Size) || B.Size.GetMin() <= 0 ||
            B.Size.GetAbsMax() > A.Size.GetAbsMax() || B.Center.GetAbsMax() > A.Size.GetAbsMax() * 2)
            return Fail();
        const FVector Low(-A.Size.X / 2, -A.Size.Y / 2, 0), High(A.Size.X / 2, A.Size.Y / 2, A.Size.Z);
        const auto Min = B.Center - B.Size / 2, Max = B.Center + B.Size / 2;
        if (Min.X < Low.X - .02 || Min.Y < Low.Y - .02 || Min.Z < Low.Z - .02 || Max.X > High.X + .02 ||
            Max.Y > High.Y + .02 || Max.Z > High.Z + .02)
            return Fail();
        A.Parts.Add(B);
    }
    A.ManifestHash = Digest;
    A.SourceUrl = Product.SourceUrl;
    A.DimensionEvidenceSummary = DescribeDimensionEvidence(Product, V);
    A.ProductId = Product.ProductId; A.ProductName = Product.Name;
    A.VariantId = V->Id; A.VariantName = V->Name; A.GeneratedAt = Time;
    A.GeneratorName = Trellis ? TEXT("TRELLIS.2 の形と写真の表面") : Version == 12 ? TEXT("局所形状・縫製・詳細素材 v12") : Version == 11 ? TEXT("写真確認済みの部品再構成 v11") : Synth ? TEXT("写真由来の素材生成") : QualityShape ? TEXT("Hunyuan3D-2.1") : Version == 7 ? TEXT("1方向生成・表面色推定") : Version == 6 ? TEXT("全高は形状比から推定した写真生成") : Version == 1 ? TEXT("Hunyuan3D") : Version == 2 ? TEXT("TripoSR") : Version == 3 ? TEXT("写真参照による形状再構成") : Version == 5 ? TEXT("1方向生成・背面/側面は推定") : TEXT("複数写真による3D生成");
    A.MeshFile = Directory / TEXT("mesh.json");
    A.ImageFile = Directory / TEXT("source-image.bin");
    A.ImageHash = ImageHash;
    A.bGeneratedStudy = true;
    // The mesh check depends only on the mesh bytes (by digest), the declared size, texture use, parts and version.
    FString MeshKey = FString::Printf(TEXT("mesh|%s|%.6f,%.6f,%.6f|%d|%d"), *A.MeshHash, A.Size.X, A.Size.Y, A.Size.Z,
                                      A.BaseColorFile.IsEmpty() ? 0 : 1, Version >= 2 ? 1 : 0);
    for (const auto &Part : A.Parts)
        MeshKey += FString::Printf(TEXT("|%.6f,%.6f,%.6f,%.6f,%.6f,%.6f"), Part.Center.X, Part.Center.Y, Part.Center.Z,
                                   Part.Size.X, Part.Size.Y, Part.Size.Z);
    if (!DigestMatches(A.MeshFile, 48 * 1024 * 1024, A.MeshHash) || !CheckPassed(MeshKey))
    {
        FGeneratedMesh Mesh;
        if (!FLocalModels::ReadMesh(A, Mesh, Error))
            return false;
        if (Version >= 2 && !FLocalModels::CoarseContainsSurface(A, Mesh))
        {
            Error = TEXT("家具の判定形状が描画メッシュを覆っていません。モデルの採用を保留しました。");
            return false;
        }
        RecordPassed(MeshKey);
    }
    // Empty source images were accepted before only if their digest matched; keep that by hashing directly.
    if (IFileManager::Get().FileSize(*(Directory / TEXT("source-image.bin"))) == 0)
    {
        TArray<uint8> Image;
        if (!FFileHelper::LoadFileToArray(Image, *(Directory / TEXT("source-image.bin"))) || Sha256(Image) != ImageHash)
            return Fail();
    }
    else if (!DigestMatches(Directory / TEXT("source-image.bin"), 16 * 1024 * 1024, ImageHash))
        return Fail();
    return true;
}
// Accepted manifests by folder, reused while every file in the folder keeps its identity (ADR-041). The layout
// load and the furniture list resolve the same models in one run; this reads and checks each model once.
struct FManifestEntry { FString Fingerprint; FAsset Asset; };
FCriticalSection GManifestLock;
TMap<FString, FManifestEntry> GManifests;
bool FolderFingerprint(const FString &Directory, FString &Out)
{
    TArray<FString> Folders, Files;
    IFileManager::Get().FindFiles(Folders, *(Directory / TEXT("*")), false, true);
    if (!Folders.IsEmpty()) return false; // published models are flat; anything else is always re-read
    IFileManager::Get().FindFiles(Files, *(Directory / TEXT("*")), true, false);
    if (Files.IsEmpty() || Files.Num() > 256) return false;
    Files.Sort();
    Out.Reset();
    for (const auto &Name : Files)
    {
        int64 Size = 0; FString Key;
        if (!FileIdentity(Directory / Name, Size, Key)) return false;
        Out += Key + TEXT("|");
    }
    return true;
}
bool Manifest(const FString &Directory, const FString &ExpectedId, const FString &ExpectedHash, FAsset &A, FString &Error)
{
    const FString Key = FPaths::ConvertRelativePathToFull(Directory).ToLower();
    FString Fingerprint;
    const bool Cacheable = FolderFingerprint(Directory, Fingerprint);
    if (Cacheable)
    {
        FScopeLock Guard(&GManifestLock);
        if (const auto *Hit = GManifests.Find(Key))
            if (Hit->Fingerprint == Fingerprint && (ExpectedId.IsEmpty() || Hit->Asset.Id == ExpectedId) &&
                (ExpectedHash.IsEmpty() || Hit->Asset.ManifestHash == ExpectedHash))
            {
                A = Hit->Asset;
                return true;
            }
    }
    FAsset Result;
    if (!ManifestUncached(Directory, ExpectedId, ExpectedHash, Result, Error))
        return false;
    if (Cacheable)
    {
        FScopeLock Guard(&GManifestLock);
        GManifests.Add(Key, {Fingerprint, Result});
    }
    A = MoveTemp(Result);
    return true;
}
FString Profile()
{
    return FString(FPlatformProcess::UserSettingsDir()) / TEXT("Yohaku/LocalGeneration/runtime.json");
}
bool Runtime(FString &Python, FString &WorkingRoot, FString &Checkpoint)
{
    TSharedPtr<FJsonObject> O;
    if (!ObjectFile(Profile(), 16384, O))
        return false;
    FString Generator, Packages, Simplification, Models, PhotoModel, Projector, Server;
    if (!O->TryGetStringField(TEXT("python"), Python) || !O->TryGetStringField(TEXT("generator"), Generator) ||
        Generator != TEXT("TRELLIS.2") || !O->TryGetStringField(TEXT("comfyRoot"), WorkingRoot) ||
        !O->TryGetStringField(TEXT("localModels"), Models) || !O->TryGetStringField(TEXT("triposrPackages"), Packages) ||
        !O->TryGetStringField(TEXT("simplificationPackages"), Simplification) ||
        !O->TryGetStringField(TEXT("photoAnalysisModel"), PhotoModel) || !O->TryGetStringField(TEXT("photoAnalysisProjector"), Projector) ||
        !O->TryGetStringField(TEXT("photoAnalysisServer"), Server))
        return false;
    Checkpoint = WorkingRoot / TEXT("models/diffusion_models/trellis_2_int8_convrot.safetensors");
    for (const FString &File : {Python, PhotoModel, Projector, Server, Checkpoint, WorkingRoot / TEXT("comfy_extras/nodes_trellis2.py"),
                                WorkingRoot / TEXT("models/vae/trellis_2_shape_vae_bf16.safetensors"), WorkingRoot / TEXT("models/clip_vision/dino_v3_vit_l.safetensors"), WorkingRoot / TEXT("models/background_removal/birefnet.safetensors")})
        if (!IFileManager::Get().FileExists(*File)) return false;
    return IFileManager::Get().DirectoryExists(*Packages) && IFileManager::Get().DirectoryExists(*Simplification);
}

} // namespace
FString FLocalModels::Root()
{
    FString R;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), R))
        R = FString(FPlatformProcess::UserSettingsDir()) / TEXT("Yohaku/Models");
    return FPaths::ConvertRelativePathToFull(R);
}
bool FLocalModels::Resolve(const FString &Id, const FString &HashValue, FAsset &A, FString &Error)
{
    if (!AssetId(Id) || !Hash(HashValue))
    {
        Error = TEXT("未対応の生成家具版です");
        return false;
    }
    FAsset Candidate;
    if (!Manifest(Root() / Id, Id, HashValue, Candidate, Error))
        return false;
    A = MoveTemp(Candidate);
    return true;
}
bool FLocalModels::CoarseContainsSurface(const FAsset &A, const FGeneratedMesh &Mesh)
{
    if (A.Parts.IsEmpty() || A.Parts.Num() > 256 || Mesh.Triangles.IsEmpty() || Mesh.Triangles.Num() % 3 ||
        Mesh.Triangles.Num() > 150000)
        return false;
    TArray<FBox> Enclosures;
    for (const auto &Part : A.Parts)
        Enclosures.Add(FBox(Part.Center - Part.Size / 2 - FVector(.02), Part.Center + Part.Size / 2 + FVector(.02)));
    for (int32 I = 0; I < Mesh.Triangles.Num(); I += 3)
    {
        FBox Triangle(ForceInit);
        for (int32 Corner = 0; Corner < 3; ++Corner)
        {
            const int32 Index = Mesh.Triangles[I + Corner];
            if (!Mesh.Vertices.IsValidIndex(Index))
                return false;
            Triangle += Mesh.Vertices[Index];
        }
        if (!Enclosures.ContainsByPredicate(
                [&](const FBox &Box) { return Box.IsInsideOrOn(Triangle.Min) && Box.IsInsideOrOn(Triangle.Max); }))
            return false;
    }
    return true;
}
bool FLocalModels::InstallBundled(int32 &Added, FString &Error)
{
    Added=0;
    const FString Folder=FPaths::ProjectDir()/TEXT("Tools/ReviewedModels"),Index=Folder/TEXT("index.json");
    if(!IFileManager::Get().FileExists(*Index))return true;
    TSharedPtr<FJsonObject> O;const TArray<TSharedPtr<FJsonValue>> *Entries=nullptr;FString Format;double Version=0;
    if(!ObjectFile(Index,16384,O)||O->Values.Num()!=3||!O->TryGetStringField(TEXT("format"),Format)||Format!=TEXT("yohaku-reviewed-model-bundle")||
       !O->TryGetNumberField(TEXT("version"),Version)||Version!=1||!O->TryGetArrayField(TEXT("entries"),Entries)||Entries->Num()>16)
    {Error=TEXT("同梱した改善版モデルの一覧を読めません。既存の家具は保持しています。");return false;}
    TSet<FString> Seen;
    for(const auto &Value:*Entries)
    {
        const TSharedPtr<FJsonObject> *Entry=nullptr;FString Id,Digest;
        if(!Value->TryGetObject(Entry)||(*Entry)->Values.Num()!=2||!(*Entry)->TryGetStringField(TEXT("id"),Id)||!AssetId(Id)||Seen.Contains(Id)||
           !(*Entry)->TryGetStringField(TEXT("manifestHash"),Digest)||!Hash(Digest))
        {Error=TEXT("同梱モデルの参照が不正です。既存の家具は保持しています。");return false;}
        Seen.Add(Id);FAsset Existing;
        const bool Present=IFileManager::Get().DirectoryExists(*(Root()/Id));
        if(Present){if(!Resolve(Id,Digest,Existing,Error))return false;continue;}
        if (IFileManager::Get().FileExists(*BundledDeletionRecord(Id))) continue;
        FAsset Source; if(!Manifest(Folder/Id,Id,Digest,Source,Error)||!Publish(Folder/Id,Existing,Error))return false;
        ++Added;
    }
    return true;
}
bool FLocalModels::StageDeletion(const FString &Id, FString &Staged, FString &Error)
{
    Error.Reset();
    if (!AssetId(Id))
        return false;
    auto &Files = IFileManager::Get();
    const FString Record = BundledDeletionRecord(Id);
    // A bundled product can otherwise be installed again on the next launch.
    const bool bRecordDeletion = Files.DirectoryExists(*(FPaths::ProjectDir() / TEXT("Tools/ReviewedModels") / Id)) &&
                                 !Files.FileExists(*Record);
    if (bRecordDeletion && !FFileHelper::SaveStringToFile(Id, *Record, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        Error = TEXT("同梱モデルの削除を記録できませんでした");
        return false;
    }
    if (!YohakuDesktop::StageForRecycle(Root() / Id, Staged))
    {
        if (bRecordDeletion)
            Files.Delete(*Record);
        return false;
    }
    return true;
}
namespace
{
// Minimal reader for the compact mesh.json written by the generators (ADR-041). It accepts a document only when
// the general JSON path below would accept it as well and yields the same values (numbers are tokenised with the
// JSON grammar and converted with FPlatformString::Atod, exactly like TJsonReader). Anything else returns false and
// the caller falls back to the general path, which alone decides rejections and their messages.
struct FMeshScanner
{
    const uint8 *P, *E;
    void Ws() { while (P < E && (*P == ' ' || *P == '\n' || *P == '\r' || *P == '\t')) ++P; }
    bool Eat(uint8 C) { Ws(); if (P < E && *P == C) { ++P; return true; } return false; }
    static bool Digit(uint8 C) { return C >= '0' && C <= '9'; }
    bool String(FString &Out)
    {
        Ws();
        if (P >= E || *P != '"') return false;
        const uint8 *S = ++P;
        while (P < E && *P != '"') { if (*P == '\\' || *P < 0x20) return false; ++P; }
        if (P >= E) return false;
        Out = FString(int32(P - S), reinterpret_cast<const ANSICHAR *>(S));
        ++P;
        return true;
    }
    bool Number(double &V)
    {
        Ws();
        const uint8 *S = P;
        if (P < E && *P == '-') ++P;
        if (P >= E) return false;
        if (*P == '0') ++P;
        else if (*P >= '1' && *P <= '9') while (P < E && Digit(*P)) ++P;
        else return false;
        if (P < E && *P == '.') { ++P; if (P >= E || !Digit(*P)) return false; while (P < E && Digit(*P)) ++P; }
        if (P < E && (*P == 'e' || *P == 'E'))
        {
            ++P;
            if (P < E && (*P == '+' || *P == '-')) ++P;
            if (P >= E || !Digit(*P)) return false;
            while (P < E && Digit(*P)) ++P;
        }
        TCHAR Buffer[64];
        const int64 Len = P - S;
        if (Len < 1 || Len >= 64) return false;
        for (int64 I = 0; I < Len; ++I) Buffer[I] = TCHAR(S[I]);
        Buffer[Len] = 0;
        V = FPlatformString::Atod(Buffer);
        return FMath::IsFinite(V);
    }
    template <int32 N> bool Tuple(double (&Out)[N])
    {
        if (!Eat('[')) return false;
        for (int32 I = 0; I < N; ++I)
            if ((I && !Eat(',')) || !Number(Out[I])) return false;
        return Eat(']');
    }
    template <int32 N, typename F> bool TupleArray(int32 Limit, F &&Add)
    {
        if (!Eat('[')) return false;
        if (Eat(']')) return true;
        for (int32 Count = 0;; ++Count)
        {
            double Value[N];
            if (Count >= Limit || !Tuple(Value)) return false;
            Add(Value);
            if (Eat(']')) return true;
            if (!Eat(',')) return false;
        }
    }
};
bool AcceptGlass(const TArray<double> &Glass, const FGeneratedMesh &M, TArray<int32> &Out)
{
    for (const double Value : Glass)
    {
        if (Value < 0 || Value >= M.Triangles.Num() / 3 || Value != FMath::FloorToDouble(Value) || (Out.Num() && Value <= Out.Last())) return false;
        Out.Add(int32(Value));
    }
    return Out.Num() > 0 && Out.Num() < M.Triangles.Num() / 3;
}
bool FastMesh(const TArray<uint8> &Bytes, const FAsset &A, FGeneratedMesh &Out)
{
    FMeshScanner S{Bytes.GetData(), Bytes.GetData() + Bytes.Num()};
    double Version = 0;
    FString Units;
    TArray<FVector> Vertices, Colors;
    TArray<double> Triangles, Glass;
    TArray<FVector2D> UVs;
    TSet<FString> Keys;
    bool HasUV = false, HasColors = false, HasGlass = false;
    if (!S.Eat('{')) return false;
    for (;;)
    {
        FString Key;
        if (!S.String(Key) || Keys.Contains(Key) || !S.Eat(':')) return false;
        Keys.Add(Key);
        if (Key == TEXT("version")) { if (!S.Number(Version)) return false; }
        else if (Key == TEXT("units")) { if (!S.String(Units)) return false; }
        else if (Key == TEXT("vertices"))
        { if (!S.TupleArray<3>(150000, [&](const double *V) { Vertices.Add(FVector(V[0], V[1], V[2])); })) return false; }
        else if (Key == TEXT("triangles") || Key == TEXT("glass"))
        {
            HasGlass |= Key == TEXT("glass");
            TArray<double> &List = Key == TEXT("glass") ? Glass : Triangles;
            if (!S.Eat('[')) return false;
            if (!S.Eat(']'))
                for (;;)
                {
                    double Index;
                    if (List.Num() >= 900000 || !S.Number(Index)) return false;
                    List.Add(Index);
                    if (S.Eat(']')) break;
                    if (!S.Eat(',')) return false;
                }
        }
        else if (Key == TEXT("uvs"))
        { HasUV = true; if (!S.TupleArray<2>(150000, [&](const double *V) { UVs.Add(FVector2D(V[0], V[1])); })) return false; }
        else if (Key == TEXT("colors"))
        { HasColors = true; if (!S.TupleArray<3>(150000, [&](const double *V) { Colors.Add(FVector(V[0], V[1], V[2])); })) return false; }
        else return false;
        if (S.Eat('}')) break;
        if (!S.Eat(',')) return false;
    }
    S.Ws();
    if (S.P != S.E) return false;
    // Same acceptance rules as the general path.
    const bool V2 = !A.BaseColorFile.IsEmpty();
    if (Version != (V2 ? 2 : 1) || (HasGlass && !V2) || Keys.Num() != (V2 ? 6 : 4) + (HasGlass ? 1 : 0) || Units != TEXT("mm-x-depth-height") ||
        !Keys.Contains(TEXT("vertices")) || !Keys.Contains(TEXT("triangles")) || Vertices.Num() < 100 ||
        Vertices.Num() > 150000 || Triangles.Num() < 300 || Triangles.Num() > (V2 ? 150000 : 900000) || Triangles.Num() % 3 ||
        (V2 && (!HasUV || !HasColors)))
        return false;
    FGeneratedMesh M;
    M.Vertices = MoveTemp(Vertices);
    FBox Bounds(ForceInit);
    for (const auto &Point : M.Vertices) Bounds += Point;
    if (!Bounds.GetSize().Equals(A.Size, .02) || FMath::Abs(Bounds.Min.Z) > .01 ||
        FMath::Abs(Bounds.GetCenter().X) > .01 || FMath::Abs(Bounds.GetCenter().Y) > .01)
        return false;
    M.Triangles.Reserve(Triangles.Num());
    for (const double Index : Triangles)
    {
        if (Index < 0 || Index >= M.Vertices.Num() || Index != FMath::FloorToDouble(Index)) return false;
        M.Triangles.Add(int32(Index));
    }
    for (int32 I = 0; I < M.Triangles.Num(); I += 3)
        if (FVector::CrossProduct(M.Vertices[M.Triangles[I + 1]] - M.Vertices[M.Triangles[I]],
                                  M.Vertices[M.Triangles[I + 2]] - M.Vertices[M.Triangles[I]])
                .SizeSquared() < 1e-12)
            return false;
    if (V2)
    {
        if (UVs.Num() != M.Vertices.Num() || Colors.Num() != M.Vertices.Num()) return false;
        for (const auto &P : UVs)
            if (P.ContainsNaN() || P.X < 0 || P.Y < 0 || P.X > 1 || P.Y > 1) return false;
        M.UVs = MoveTemp(UVs);
        M.Colors.Reserve(Colors.Num());
        for (const auto &P : Colors)
        {
            if (P.GetMin() < 0 || P.GetMax() > 1) return false;
            M.Colors.Add(FLinearColor(P.X, P.Y, P.Z, 1));
        }
    }
    if (HasGlass && !AcceptGlass(Glass, M, M.Glass)) return false;
    Out = MoveTemp(M);
    return true;
}
bool ReadMeshGeneral(const FAsset &A, FGeneratedMesh &Out, FString &Error);
} // namespace
bool FLocalModels::ReadMesh(const FAsset &A, FGeneratedMesh &Out, FString &Error)
{
    TArray<uint8> Bytes;
    const int64 Size = IFileManager::Get().FileSize(*A.MeshFile);
    if (Size >= 1 && Size <= 48 * 1024 * 1024 && FFileHelper::LoadFileToArray(Bytes, *A.MeshFile) &&
        !Bytes.ContainsByPredicate([](uint8 B) { return B == 0 || B >= 0x80; }) && Sha256(Bytes) == A.MeshHash &&
        FastMesh(Bytes, A, Out))
        return true;
    return ReadMeshGeneral(A, Out, Error);
}
namespace
{
bool ReadMeshGeneral(const FAsset &A, FGeneratedMesh &Out, FString &Error)
{
    auto Fail = [&]() {
        Error = TEXT("生成形状の形式・ハッシュ・外寸が不正です");
        return false;
    };
    TSharedPtr<FJsonObject> O;
    FString Digest;
    if (!ObjectFile(A.MeshFile, 48 * 1024 * 1024, O, &Digest) || Digest != A.MeshHash)
        return Fail();
    double Version = 0;
    FString Units;
    const TArray<TSharedPtr<FJsonValue>> *V = nullptr, *T = nullptr;
    if (!O->TryGetNumberField(TEXT("version"), Version) || Version != (A.BaseColorFile.IsEmpty() ? 1 : 2) ||
        (O->HasField(TEXT("glass")) && Version != 2) || O->Values.Num() != (Version == 1 ? 4 : 6) + (O->HasField(TEXT("glass")) ? 1 : 0) || !O->TryGetStringField(TEXT("units"), Units) ||
        Units != TEXT("mm-x-depth-height") || !O->TryGetArrayField(TEXT("vertices"), V) || V->Num() < 100 ||
        V->Num() > 150000 || !O->TryGetArrayField(TEXT("triangles"), T) || T->Num() < 300 ||
        T->Num() > (Version == 2 ? 150000 : 900000) || T->Num() % 3)
        return Fail();
    FGeneratedMesh M;
    FBox Bounds(ForceInit);
    for (auto P : *V)
    {
        FVector Point;
        if (!Vec(P, Point))
            return Fail();
        M.Vertices.Add(Point);
        Bounds += Point;
    }
    if (!Bounds.GetSize().Equals(A.Size, .02) || FMath::Abs(Bounds.Min.Z) > .01 ||
        FMath::Abs(Bounds.GetCenter().X) > .01 || FMath::Abs(Bounds.GetCenter().Y) > .01)
        return Fail();
    for (auto P : *T)
    {
        double Index;
        if (!P->TryGetNumber(Index) || !FMath::IsFinite(Index) || Index < 0 || Index >= M.Vertices.Num() ||
            Index != FMath::FloorToDouble(Index))
            return Fail();
        M.Triangles.Add(int32(Index));
    }
    for (int32 I = 0; I < M.Triangles.Num(); I += 3)
        if (FVector::CrossProduct(M.Vertices[M.Triangles[I + 1]] - M.Vertices[M.Triangles[I]],
                                  M.Vertices[M.Triangles[I + 2]] - M.Vertices[M.Triangles[I]])
                .SizeSquared() < 1e-12)
            return Fail();
    if (Version == 2)
    {
        const TArray<TSharedPtr<FJsonValue>> *UV = nullptr, *Colors = nullptr;
        if (!O->TryGetArrayField(TEXT("uvs"), UV) || UV->Num() != M.Vertices.Num() ||
            !O->TryGetArrayField(TEXT("colors"), Colors) || Colors->Num() != M.Vertices.Num())
            return Fail();
        for (const auto &Value : *UV)
        {
            const TArray<TSharedPtr<FJsonValue>> *Pair = nullptr;
            FVector2D P;
            if (!Value->TryGetArray(Pair) || Pair->Num() != 2 || !(*Pair)[0]->TryGetNumber(P.X) ||
                !(*Pair)[1]->TryGetNumber(P.Y) || P.ContainsNaN() || P.X < 0 || P.Y < 0 || P.X > 1 || P.Y > 1)
                return Fail();
            M.UVs.Add(P);
        }
        for (const auto &Value : *Colors)
        {
            FVector P;
            if (!Vec(Value, P) || P.GetMin() < 0 || P.GetMax() > 1)
                return Fail();
            M.Colors.Add(FLinearColor(P.X, P.Y, P.Z, 1));
        }
        if (O->HasField(TEXT("glass")))
        {
            const TArray<TSharedPtr<FJsonValue>> *Values = nullptr;
            TArray<double> Glass;
            if (!O->TryGetArrayField(TEXT("glass"), Values)) return Fail();
            for (const auto &Value : *Values)
            {
                double Index;
                if (!Value->TryGetNumber(Index)) return Fail();
                Glass.Add(Index);
            }
            if (!AcceptGlass(Glass, M, M.Glass)) return Fail();
        }
    }
    Out = MoveTemp(M);
    return true;
}
} // namespace
bool FLocalModels::Publish(const FString &Job, FAsset &Out, FString &Error)
{
    FAsset A;
    if (!Manifest(Job, TEXT(""), TEXT(""), A, Error))
        return false;
    const FString Dest = Root() / A.Id,
                  Temp = Root() / (TEXT("pending-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    auto &Files = IFileManager::Get();
    if (Files.DirectoryExists(*Dest))
        return Resolve(A.Id, A.ManifestHash, Out, Error);
    Files.MakeDirectory(*Temp, true);
    ON_SCOPE_EXIT
    {
        if (FPaths::DirectoryExists(Temp))
            IFileManager::Get().DeleteDirectory(*Temp, false, true);
    };
    TArray<FString> CopyNames{TEXT("manifest.json"), TEXT("mesh.json"), TEXT("source-image.bin")};
    for (const auto &Photo : A.PhotoUseRows)
    {
        if (!Photo.Thumbnail.IsEmpty()) CopyNames.AddUnique(FPaths::GetCleanFilename(Photo.Thumbnail));
        if (!Photo.Comparison.IsEmpty()) CopyNames.AddUnique(FPaths::GetCleanFilename(Photo.Comparison));
    }
    if (!A.BaseColorFile.IsEmpty())
        CopyNames.Append({TEXT("base-color.png"), TEXT("normal.png"), TEXT("roughness.png"), TEXT("metallic.png"),
                          TEXT("recipe.json"), TEXT("quality.json")});
    if (A.Id.StartsWith(TEXT("study-mv-")))
    {
        TSharedPtr<FJsonObject> ManifestObject;
        if (!ObjectFile(Job / TEXT("manifest.json"), 1024 * 1024, ManifestObject)) return false;
        CopyNames.Add(TEXT("conditioning.json"));
        for (const auto &Photo : ManifestObject->GetObjectField(TEXT("inputs"))->GetArrayField(TEXT("photos")))
        {
            CopyNames.Add(Photo->AsObject()->GetStringField(TEXT("file")));
            CopyNames.Add(Photo->AsObject()->GetStringField(TEXT("processedFile")));
        }
        if (const double Form = ManifestObject->GetNumberField(TEXT("version")); Form >= 10 && Form != 13)
        {
            TSharedPtr<FJsonObject> Recipe;
            if (!ObjectFile(Job/TEXT("recipe.json"),1024*1024,Recipe)) return false;
            const auto Evidence=Recipe->GetObjectField(TEXT("texture"))->GetObjectField(TEXT("synthesis"))->GetObjectField(TEXT("plan"))->GetObjectField(TEXT("analysis"))->GetObjectField(TEXT("surfaceEvidence"));
            for (const auto &Source : Evidence->GetArrayField(TEXT("sources"))) CopyNames.AddUnique(Source->AsObject()->GetStringField(TEXT("file")));
            if (ManifestObject->GetNumberField(TEXT("version"))>=11) CopyNames.Add(TEXT("upholstery-recipe.json"));
            if (ManifestObject->GetNumberField(TEXT("version"))==12)CopyNames.Append({TEXT("detail-normal.png"),TEXT("detail-roughness.png"),TEXT("detail-mask.png")});
            if(Evidence->HasField(TEXT("materialGeneration")))CopyNames.Append({TEXT("generated-material.json"),TEXT("generated-material-raw.png"),TEXT("generated-material-tile.png")});
        }
    }
    for (const auto &Name : CopyNames)
        if (Files.Copy(*(Temp / Name), *(Job / Name), false) != COPY_OK)
        {
            Error = TEXT("生成家具を保存できません");
            return false;
        }
    FAsset Copied;
    if (!Manifest(Temp, A.Id, A.ManifestHash, Copied, Error))
        return false;
    if (!::MoveFileExW(*Temp, *Dest, MOVEFILE_WRITE_THROUGH))
    {
        Error = TEXT("生成試作を確定できません。元のデータは保持しました");
        return false;
    }
    return Resolve(A.Id, A.ManifestHash, Out, Error);
}
TArray<FAsset> FLocalModels::List(bool IncludeHidden, FString *Error)
{
    if (Error) Error->Reset();
    TArray<FString> Folders;
    IFileManager::Get().FindFiles(Folders, *(Root() / TEXT("*")), false, true);
    TArray<FAsset> Result;
    Folders.Sort();
    TSet<FString> Hidden;
    FString LibraryError;
    if (!ReadHidden(Hidden, LibraryError))
    { if (Error) *Error = LibraryError; return Result; }
    for (auto Folder : Folders)
    {
        if (!AssetId(Folder) || (!IncludeHidden && Hidden.Contains(Folder)))
            continue;
        FAsset A;
        FString Error;
        if (Manifest(Root() / Folder, Folder, TEXT(""), A, Error))
            Result.Add(MoveTemp(A));
    }
    Result.Sort([](const FAsset &A, const FAsset &B) { return A.GeneratedAt == B.GeneratedAt ? A.Id < B.Id : A.GeneratedAt > B.GeneratedAt; });
    SaveVerificationCache();
    return Result;
}
FLocalGeneration::~FLocalGeneration()
{
    Cancel();
}
bool FLocalGeneration::Available() const
{
    FString P, C, M;
    return Runtime(P, C, M) &&
           IFileManager::Get().FileExists(*(FPaths::ProjectDir() / TEXT("Tools/local-3d-worker.py")));
}
bool FLocalModels::ReadGenerationSource(const FAsset &Asset, FProductSource &Source, FGuid &Candidate, FString &Error, bool bSurfaceOnly)
{
    Error = TEXT("このモデルの再生成に必要な元写真を確認できません。");
    FAsset Verified;
    TSharedPtr<FJsonObject> Record;
    const TSharedPtr<FJsonObject> *SourceRecord = nullptr;
    FString CandidateId;
    if (Asset.ManifestHash.IsEmpty() ||
        !Resolve(Asset.Id, Asset.ManifestHash, Verified, Error) ||
        Asset.VariantId != Verified.VariantId ||
        (bSurfaceOnly && !Verified.bSurfaceRebuildSupported) ||
        !ObjectFile(Root() / Asset.Id / TEXT("manifest.json"), 1024 * 1024, Record) ||
        !Record->TryGetObjectField(TEXT("source"), SourceRecord) || !DecodeProduct(*SourceRecord, Source) ||
        !Record->TryGetStringField(TEXT("candidateId"), CandidateId) || !FGuid::Parse(CandidateId, Candidate) ||
        !Candidate.IsValid())
    {
        if (Error.IsEmpty()) Error = TEXT("このモデルの再生成に必要な元写真を確認できません。");
        return false;
    }
    return true;
}
bool FLocalGeneration::Start(const FProductSource &P, const FGuid &Candidate, const FString &Variant, FString &Error,
                            const FString &SurfaceModel, const FString &SurfaceHash, bool bFreshShape)
{
    if (Busy())
        return false;
    if (const FString Block = ProductGenerationBlock(P); !Block.IsEmpty())
    { Error = Block; return false; }
    FString Python, Comfy, Checkpoint;
    if (!Runtime(Python, Comfy, Checkpoint) || !Available())
    {
        Error = TEXT("ローカル生成の準備が必要です。有料サービスは使用しません。");
        return false;
    }
    const auto *V = P.Variants.FindByPredicate([&](const auto &X) { return X.Id == Variant && !X.ImageUrl.IsEmpty(); });
    FProductSource Validated;
    if (!Candidate.IsValid() || !V || !DecodeProduct(ProductToJson(P), Validated))
    {
        Error = TEXT("写真に対応する色・仕様を選択してください");
        return false;
    }
    if (V->Images.IsEmpty())
    {
        Error = TEXT("写真の情報がありません。商品を読み込み直してください。");
        return false;
    }
    FAsset Base;
    if (!SurfaceModel.IsEmpty() &&
        (SurfaceHash.IsEmpty() || !FLocalModels::Resolve(SurfaceModel, SurfaceHash, Base, Error) ||
         Base.ProductId != P.ProductId || Base.VariantId != Variant))
    {
        Error = TEXT("元の家具モデルを確認できません。表面の作り直しを中止しました。");
        return false;
    }
    JobDirectory = FLocalModels::Root() / (TEXT("jobs/") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    IFileManager::Get().MakeDirectory(*JobDirectory, true);
    auto O = MakeShared<FJsonObject>();
    O->SetObjectField(TEXT("source"), ProductToJson(P));
    O->SetStringField(TEXT("candidateId"), Candidate.ToString(EGuidFormats::DigitsWithHyphens));
    O->SetStringField(TEXT("variantId"), Variant);
    O->SetStringField(TEXT("assetId"),
                      TEXT("study-mv-") + FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower());
    O->SetNumberField(TEXT("seed"), bFreshShape ? 43u + FGuid::NewGuid().A % (MAX_int32 - 42u) : 42u);
    if (!SurfaceModel.IsEmpty())
    {
        O->SetStringField(TEXT("surfaceModel"), SurfaceModel);
        O->SetStringField(TEXT("surfaceHash"), SurfaceHash);
    }
    FString Json;
    FJsonSerializer::Serialize(O, TJsonWriterFactory<>::Create(&Json));
    if (!FFileHelper::SaveStringToFile(Json, *(JobDirectory / TEXT("job.json")),
                                       FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        Error = TEXT("生成入力を保存できません");
        GenerationJobStorage::Finish(JobDirectory, TEXT("failed"));
        return false;
    }
    const FString Worker = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Tools/local-3d-worker.py"));
    const FString GroupName=TEXT("Local\\YohakuGeneration-")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
    ProcessGroup=::CreateJobObjectW(nullptr,*GroupName);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION Limits{};
    Limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if(!ProcessGroup||!::SetInformationJobObject(ProcessGroup,JobObjectExtendedLimitInformation,&Limits,sizeof(Limits)))
    {
        if(ProcessGroup)::CloseHandle(ProcessGroup);ProcessGroup=nullptr;
        Error=TEXT("生成プロセスの終了管理を準備できません");
        GenerationJobStorage::Finish(JobDirectory, TEXT("failed"));
        return false;
    }
    const FString Args =
        FString::Printf(TEXT("\"%s\" \"%s\" \"%s\" \"--process-group=%s\""), *Worker, *(JobDirectory / TEXT("job.json")), *Profile(),*GroupName);
    Handle = FPlatformProcess::CreateProc(*Python, *Args, false, true, true, &ProcessId, 0, *Comfy, nullptr);
    if (!Handle.IsValid())
    {
        CloseProcessGroup();
        Error = TEXT("ローカル生成を起動できません");
        GenerationJobStorage::Finish(JobDirectory, TEXT("failed"));
        return false;
    }
    Result.Reset();
    Started = FPlatformTime::Seconds();
    Status = TEXT("写真から形と色・表面の生成を開始しました");
    return true;
}
void FLocalGeneration::Poll()
{
    if (!Busy())
        return;
    TSharedPtr<FJsonObject> O;
    FString WorkerFailure;
    if (ObjectFile(JobDirectory / TEXT("status.json"), 16384, O))
    {
        FString S;
        if (O->TryGetStringField(TEXT("message"), S) && S.Len() <= 1000)
            Status = S;
        FString State;
        if (O->TryGetStringField(TEXT("state"), State) && State == TEXT("failed") && !S.IsEmpty() && S.Len() <= 1000)
            WorkerFailure = S;
    }
    if (FPlatformTime::Seconds() - Started > 1800)
    {
        Cancel();
        Status = TEXT("ローカル生成の制限時間を超えました。部屋は保持しました");
        return;
    }
    if (FPlatformProcess::IsProcRunning(Handle))
        return;
    int32 Code = -1;
    FPlatformProcess::GetProcReturnCode(Handle, &Code);
    FPlatformProcess::CloseProc(Handle);
    Handle.Reset();
    CloseProcessGroup();
    FAsset A;
    FString E;
    if (Code == 0 && FLocalModels::Publish(JobDirectory, A, E))
    {
        Result = MoveTemp(A);
        GenerationJobStorage::Finish(JobDirectory, TEXT("published"));
        GenerationJobStorage::RemovePublishedCopies(JobDirectory, FLocalModels::Root() / Result->Id);
        Status = Result->Id.StartsWith(TEXT("study-mv-")) ? Result->QualitySummary : Result->Id.StartsWith(TEXT("study-analytic-"))
                     ? TEXT("商品写真と掲載寸法を基に形状を再構成しました。部材寸法の一部・木目・反射は推定です。")
                     : TEXT("形と素材を作成しました。寸法と品質の確認結果は家具の詳細から確認できます。");
        TSharedPtr<FJsonObject> Reuse;
        FString ReusedId, ReusedHash;
        bool Reused = false;
        if (ObjectFile(JobDirectory / TEXT("reuse.json"), 4096, Reuse) &&
            Reuse->TryGetBoolField(TEXT("reused"), Reused) && Reused &&
            Reuse->TryGetStringField(TEXT("id"), ReusedId) && ReusedId == Result->Id &&
            Reuse->TryGetStringField(TEXT("manifestHash"), ReusedHash) && ReusedHash == Result->ManifestHash)
            Status = TEXT("保存済みの同一モデルを再利用しました。") + Status;
    }
    else
    {
        Result.Reset();
        GenerationJobStorage::Finish(JobDirectory, TEXT("failed"));
        Status = !E.IsEmpty() ? E : !WorkerFailure.IsEmpty() ? WorkerFailure
                                                            : TEXT("ローカル生成に失敗しました。部屋は保持しました。診断ログを確認してください。");
    }
}
void FLocalGeneration::CloseProcessGroup()
{
    if(!ProcessGroup)return;
    // Membership precedes every worker child launch. This also contains children
    // created during cancellation, unlike a one-time descendant PID snapshot.
    // Windows removes a terminated CUDA process from Job accounting before its
    // process handle signals (measured ~67ms). Retain member handles before the
    // termination request and wait on the actual process objects as well.
    TArray<FProcHandle> Members;
    TArray<uint8> IdBuffer;IdBuffer.SetNumZeroed(65536);
    auto *Ids=reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST *>(IdBuffer.GetData());
    if(::QueryInformationJobObject(ProcessGroup,JobObjectBasicProcessIdList,Ids,IdBuffer.Num(),nullptr))
        for(DWORD I=0;I<Ids->NumberOfProcessIdsInList;++I){auto Member=FPlatformProcess::OpenProcess(uint32(Ids->ProcessIdList[I]));if(Member.IsValid())Members.Add(Member);}
    ::TerminateJobObject(ProcessGroup,0);
    for(auto &Member:Members){FPlatformProcess::WaitForProc(Member);FPlatformProcess::CloseProc(Member);}
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION Accounting{};
    while(::QueryInformationJobObject(ProcessGroup,JobObjectBasicAccountingInformation,&Accounting,sizeof(Accounting),nullptr)&&Accounting.ActiveProcesses)
        FPlatformProcess::Sleep(.01f);
    ::CloseHandle(ProcessGroup);ProcessGroup=nullptr;
}
void FLocalGeneration::Cancel()
{
    if (Handle.IsValid())
    {
        // Stop the sole external membership producer before draining the Job.
        // A worker interrupted between OpenJobObject and AssignProcess cannot
        // join after the zero-members check and start another child.
        FPlatformProcess::TerminateProc(Handle, false);
        FPlatformProcess::WaitForProc(Handle);
        CloseProcessGroup();
        FPlatformProcess::CloseProc(Handle);
        Handle.Reset();
        Status = TEXT("生成を中止しました。部屋は変更していません。");
        GenerationJobStorage::Finish(JobDirectory, TEXT("cancelled"));
    }
    Result.Reset();
}
} // namespace Yohaku

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuEnclosureTest, "Yohaku.Rendering.CollisionEnclosure",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuEnclosureTest::RunTest(const FString &)
{
    using namespace Yohaku;
    FGeneratedMesh Mesh;
    Mesh.Vertices = {{0, 0, 0}, {10, 0, 0}, {0, 10, 0}};
    Mesh.Triangles = {0, 1, 2};
    FAsset A;
    A.Parts = {{{5, 5, 0}, {10, 10, 1}}};
    TestTrue(TEXT("Complete triangle enclosed"), FLocalModels::CoarseContainsSurface(A, Mesh));
    A.Parts = {{{0, 0, 0}, {1, 1, 1}}, {{10, 0, 0}, {1, 1, 1}}, {{0, 10, 0}, {1, 1, 1}}};
    TestFalse(TEXT("Vertex-only boxes leave a surface hole"), FLocalModels::CoarseContainsSurface(A, Mesh));
    A.Parts.Reset();
    TestFalse(TEXT("Missing collision fails"), FLocalModels::CoarseContainsSurface(A, Mesh));
    A.Parts = {{{5, 5, 0}, {10, 10, 1}}};
    Mesh.Triangles[2] = 99;
    TestFalse(TEXT("Invalid index fails without partial result"), FLocalModels::CoarseContainsSurface(A, Mesh));
    Mesh.Triangles.Reset();
    TestFalse(TEXT("Empty surface is not verified"), FLocalModels::CoarseContainsSurface(A, Mesh));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuAppearanceFallbackTest, "Yohaku.Rendering.AppearanceFallback",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuAppearanceFallbackTest::RunTest(const FString &)
{
    FString IsolatedRoot;
    const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/user-products/14486-material-fallback"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), IsolatedRoot) || !IFileManager::Get().FileExists(*(Fixture / TEXT("manifest.json"))))
    { AddInfo(TEXT("Appearance fixture requires isolated root and generated fixture")); return true; }
    Yohaku::FAsset Asset; FString Error;
    TestTrue(TEXT("Publish disclosed foreground fallback"), Yohaku::FLocalModels::Publish(Fixture, Asset, Error));
    if (Asset.Id.IsEmpty()) AddError(Error);
    else TestTrue(TEXT("Published name discloses estimate"), Asset.GeneratorName.Contains(TEXT("表面色推定")));
    // Corrupt the manifest fields while keeping all referenced files present.
    for (const FString Field : {TEXT("mode"), TEXT("reason"), TEXT("measuredProjectedFraction"), TEXT("foregroundRgb")})
    {
        const FString Bad = IsolatedRoot / (TEXT("rejected-appearance-") + Field);
        auto &Files=IFileManager::Get();Files.MakeDirectory(*Bad,true);
        TArray<FString> Names;Files.FindFiles(Names,*(Fixture/TEXT("*")),true,false);
        for(const auto &Name:Names)Files.Copy(*(Bad/Name),*(Fixture/Name),true);
        FString Json; FFileHelper::LoadFileToString(Json, *(Bad / TEXT("manifest.json")));
        TSharedPtr<FJsonObject> Object; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        if (!Object.IsValid()) { AddError(TEXT("Fallback fixture manifest unreadable")); return false; }
        const auto Fallback = Object->GetObjectField(TEXT("appearanceFallback"));
        if (Field == TEXT("measuredProjectedFraction")) Fallback->SetNumberField(Field, .15001);
        else Fallback->SetStringField(Field, TEXT("invalid"));
        Json.Reset(); FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json, *(Bad / TEXT("manifest.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        Yohaku::FAsset Rejected;
        TestFalse(TEXT("Reject invalid fallback ") + Field, Yohaku::FLocalModels::Publish(Bad, Rejected, Error));
    }
    return true;
}
// Diagnostic: -YohakuPublishJob=<generation job folder> -YohakuModelRoot=<isolated root> publishes one job's output.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuPublishJobTest, "Yohaku.Native.PublishJob",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuPublishJobTest::RunTest(const FString &)
{
    FString Job, Root;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuPublishJob="), Job) || !FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), Root))
    { AddInfo(TEXT("Publish diagnostic needs -YohakuPublishJob and an isolated -YohakuModelRoot")); return true; }
    Yohaku::FAsset Asset; FString Error;
    if (!Yohaku::FLocalModels::Publish(FPaths::ConvertRelativePathToFull(Job), Asset, Error)) AddError(Error);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuManifestV8Test, "Yohaku.Rendering.ManifestV8",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuManifestV8Test::RunTest(const FString &)
{
    FString Root;
    const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/quality-improvement/fumi-quality-v8"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), Root) || !IFileManager::Get().FileExists(*(Fixture / TEXT("manifest.json"))))
    { AddInfo(TEXT("V8 fixture requires isolated root and generated fixture")); return true; }
    Yohaku::FAsset Asset; FString Error;
    TestTrue(TEXT("Publish single-photo v8"), Yohaku::FLocalModels::Publish(Fixture, Asset, Error));
    if (Asset.Id.IsEmpty()) AddError(Error);
    for (const FString Field : {TEXT("version"), TEXT("generator"), TEXT("checkpointHash"), TEXT("dimensionStatus"), TEXT("unexpectedOptional")})
    {
        const FString Bad = Root / (TEXT("rejected-v8-") + Field);
        auto &Files = IFileManager::Get(); Files.MakeDirectory(*Bad, true);
        TArray<FString> Names; Files.FindFiles(Names, *(Fixture / TEXT("*")), true, false);
        for (const auto &Name : Names) Files.Copy(*(Bad / Name), *(Fixture / Name), true);
        FString Json; FFileHelper::LoadFileToString(Json, *(Bad / TEXT("manifest.json")));
        TSharedPtr<FJsonObject> Object; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        if (!Object.IsValid()) { AddError(TEXT("V8 fixture manifest unreadable")); return false; }
        if (Field == TEXT("version")) Object->SetNumberField(Field, 9);
        else if (Field == TEXT("generator")) Object->GetObjectField(Field)->SetStringField(TEXT("name"), TEXT("invalid"));
        else Object->SetStringField(Field, TEXT("invalid"));
        Json.Reset(); FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json, *(Bad / TEXT("manifest.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        Yohaku::FAsset Rejected;
        TestFalse(TEXT("Reject invalid v8 ") + Field, Yohaku::FLocalModels::Publish(Bad, Rejected, Error));
    }
    for (const FString Field : {TEXT("embeddingShape"), TEXT("latentPositions")})
    {
        const FString Bad = Root / (TEXT("rejected-v8-conditioning-") + Field);
        auto &Files = IFileManager::Get(); Files.MakeDirectory(*Bad, true);
        TArray<FString> Names; Files.FindFiles(Names, *(Fixture / TEXT("*")), true, false);
        for (const auto &Name : Names) Files.Copy(*(Bad / Name), *(Fixture / Name), true);
        auto Read = [&](const TCHAR *Name) {
            FString Json; FFileHelper::LoadFileToString(Json, *(Bad / Name)); TSharedPtr<FJsonObject> Object;
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object); return Object;
        };
        auto Write = [&](const TCHAR *Name, const TSharedPtr<FJsonObject> &Object) {
            FString Json; FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
            FFileHelper::SaveStringToFile(Json, *(Bad / Name), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            TArray<uint8> Bytes; FFileHelper::LoadFileToArray(Bytes, *(Bad / Name)); return Yohaku::Sha256(Bytes);
        };
        auto Conditioning = Read(TEXT("conditioning.json")); auto Recipe = Read(TEXT("recipe.json")); auto ManifestObject = Read(TEXT("manifest.json"));
        if (!Conditioning.IsValid() || !Recipe.IsValid() || !ManifestObject.IsValid()) { AddError(TEXT("V8 fixture records unreadable")); return false; }
        if (Field == TEXT("embeddingShape")) Conditioning->SetStringField(Field, TEXT("invalid"));
        else Conditioning->SetNumberField(Field, 4095);
        Recipe->SetStringField(TEXT("conditioningHash"), Write(TEXT("conditioning.json"), Conditioning));
        ManifestObject->SetStringField(TEXT("recipeHash"), Write(TEXT("recipe.json"), Recipe));
        Write(TEXT("manifest.json"), ManifestObject);
        Yohaku::FAsset Rejected;
        TestFalse(TEXT("Reject invalid v8 conditioning ") + Field, Yohaku::FLocalModels::Publish(Bad, Rejected, Error));
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuVerificationCacheTest, "Yohaku.Rendering.VerificationCache",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuVerificationCacheTest::RunTest(const FString &)
{
    FString Root;
    const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/quality-improvement/fumi-quality-v8"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), Root) || !IFileManager::Get().FileExists(*(Fixture / TEXT("manifest.json"))))
    { AddInfo(TEXT("Verification cache test requires isolated root and generated fixture")); return true; }
    Yohaku::FAsset Asset; FString Error;
    if (!Yohaku::FLocalModels::Publish(Fixture, Asset, Error)) { AddError(Error); return false; }
    Yohaku::FAsset Restored;
    TestTrue(TEXT("Resolve populates cache"), Yohaku::FLocalModels::Resolve(Asset.Id, Asset.ManifestHash, Restored, Error));
    Yohaku::FLocalModels::List(true);
    TestTrue(TEXT("Cache file written"), IFileManager::Get().FileExists(*(Yohaku::FLocalModels::Root() / TEXT("verification-cache.json"))));
    TestTrue(TEXT("Cached resolve still succeeds"), Yohaku::FLocalModels::Resolve(Asset.Id, Asset.ManifestHash, Restored, Error));
    // Same-size edits with the last-write time put back must still be detected, for the mesh and a texture map.
    for (const TCHAR *Name : {TEXT("mesh.json"), TEXT("base-color.png")})
    {
        const FString Path = Yohaku::FLocalModels::Root() / Asset.Id / Name;
        TArray<uint8> Original; FFileHelper::LoadFileToArray(Original, *Path);
        if (Original.Num() < 200) { AddError(FString(TEXT("Fixture file too small: ")) + Name); return false; }
        HANDLE Before = ::CreateFileW(*Path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        FILETIME Created, Accessed, Written; ::GetFileTime(Before, &Created, &Accessed, &Written); ::CloseHandle(Before);
        TArray<uint8> Changed = Original;
        const int32 At = FString(Name) == TEXT("mesh.json") ? Changed.IndexOfByPredicate([](uint8 B) { return B >= '1' && B <= '8'; }) : Changed.Num() / 2;
        Changed[At] = FString(Name) == TEXT("mesh.json") ? Changed[At] + 1 : Changed[At] ^ 0x5A;
        auto WriteKeepingTime = [&](const TArray<uint8> &Bytes) {
            FFileHelper::SaveArrayToFile(Bytes, *Path);
            HANDLE After = ::CreateFileW(*Path, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            ::SetFileTime(After, &Created, &Accessed, &Written); ::CloseHandle(After);
        };
        WriteKeepingTime(Changed);
        TestFalse(FString(TEXT("Detect same-size edit after cache: ")) + Name, Yohaku::FLocalModels::Resolve(Asset.Id, Asset.ManifestHash, Restored, Error));
        TestFalse(FString(TEXT("Library hides edited model: ")) + Name,
                  Yohaku::FLocalModels::List(true).ContainsByPredicate([&](const auto &A) { return A.Id == Asset.Id; }));
        WriteKeepingTime(Original);
        TestTrue(FString(TEXT("Restored file resolves again: ")) + Name, Yohaku::FLocalModels::Resolve(Asset.Id, Asset.ManifestHash, Restored, Error));
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuFastMeshTest, "Yohaku.Rendering.FastMesh",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuFastMeshTest::RunTest(const FString &)
{
    FString Root;
    const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/quality-improvement/fumi-quality-v8"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), Root) || !IFileManager::Get().FileExists(*(Fixture / TEXT("manifest.json"))))
    { AddInfo(TEXT("Fast mesh test requires isolated root and generated fixture")); return true; }
    Yohaku::FAsset Published; FString Error;
    if (!Yohaku::FLocalModels::Publish(Fixture, Published, Error)) { AddError(Error); return false; }
    auto Same = [](const Yohaku::FGeneratedMesh &X, const Yohaku::FGeneratedMesh &Y) {
        return X.Vertices == Y.Vertices && X.Triangles == Y.Triangles && X.UVs == Y.UVs && X.Colors == Y.Colors && X.Glass == Y.Glass;
    };
    int32 Compared = 0;
    for (const auto &A : Yohaku::FLocalModels::List(true))
    {
        TArray<uint8> Bytes; FFileHelper::LoadFileToArray(Bytes, *A.MeshFile);
        Yohaku::FGeneratedMesh Fast, General;
        const bool FastOk = Yohaku::FastMesh(Bytes, A, Fast), GeneralOk = Yohaku::ReadMeshGeneral(A, General, Error);
        TestTrue(TEXT("General path accepts listed model ") + A.Id, GeneralOk);
        TestTrue(TEXT("Fast path accepts generator output ") + A.Id, FastOk);
        if (FastOk && GeneralOk) { TestTrue(TEXT("Fast mesh identical ") + A.Id, Same(Fast, General)); ++Compared; }
    }
    TestTrue(TEXT("At least one model compared"), Compared > 0);
    // Mutations: the fast path must never accept what the general path rejects, and must agree when both accept.
    TArray<uint8> Original; FFileHelper::LoadFileToArray(Original, *Published.MeshFile);
    const FString Text = FString(Original.Num(), reinterpret_cast<const ANSICHAR *>(Original.GetData()));
    const int32 Tri = Text.Find(TEXT("\"triangles\":[")) + 13;
    int32 TriEnd = Tri; while (TriEnd < Text.Len() && FChar::IsDigit(Text[TriEnd])) ++TriEnd;
    const TArray<TPair<FString, bool>> Cases{
        {Text.LeftChop(1) + TEXT(",\"version\":2}"), true /* general JSON keeps the last duplicate; fast path defers */}, {Text + TEXT("x"), false},
        {Text.Replace(TEXT("\"version\":2"), TEXT("\"version\":3")), false},
        {Text.Left(Tri) + TEXT("9999999") + Text.Mid(TriEnd), false}, {Text.Left(Tri) + TEXT("1.5") + Text.Mid(TriEnd), false},
        {Text.Replace(TEXT("{\"version\""), TEXT("{ \"version\"")), true},
        {Text.Replace(TEXT("mm-x-depth-height"), TEXT("mm-x-depth\\u002dheight")), true},
        // Glass: ascending triangle numbers of the mesh, never all of it.
        {Text.LeftChop(1) + TEXT(",\"glass\":[0,2,5]}"), true}, {Text.LeftChop(1) + TEXT(",\"glass\":[]}"), false},
        {Text.LeftChop(1) + TEXT(",\"glass\":[2,2]}"), false}, {Text.LeftChop(1) + TEXT(",\"glass\":[5,2]}"), false},
        {Text.LeftChop(1) + TEXT(",\"glass\":[-1]}"), false}, {Text.LeftChop(1) + TEXT(",\"glass\":[1.5]}"), false},
        {Text.LeftChop(1) + TEXT(",\"glass\":[9999999]}"), false}, {Text.LeftChop(1) + TEXT(",\"glass\":3}"), false}};
    const FString Temp = Root / TEXT("fast-mesh-case.json");
    for (int32 I = 0; I < Cases.Num(); ++I)
    {
        FTCHARToUTF8 Utf8(*Cases[I].Key);
        TArray<uint8> Bytes; Bytes.Append(reinterpret_cast<const uint8 *>(Utf8.Get()), Utf8.Length());
        FFileHelper::SaveArrayToFile(Bytes, *Temp);
        Yohaku::FAsset A = Published; A.MeshFile = Temp; A.MeshHash = Yohaku::Sha256(Bytes);
        Yohaku::FGeneratedMesh Fast, General, Whole;
        const bool FastOk = Yohaku::FastMesh(Bytes, A, Fast), GeneralOk = Yohaku::ReadMeshGeneral(A, General, Error);
        TestEqual(FString::Printf(TEXT("General verdict for case %d"), I), GeneralOk, Cases[I].Value);
        if (FastOk) TestTrue(FString::Printf(TEXT("Fast only accepts what general accepts, case %d"), I), GeneralOk && Same(Fast, General));
        if (I == 7) TestTrue(TEXT("Glass triangles read by both paths"), FastOk && GeneralOk && Fast.Glass == TArray<int32>{0, 2, 5} && General.Glass == Fast.Glass);
        TestEqual(FString::Printf(TEXT("ReadMesh verdict for case %d"), I), Yohaku::FLocalModels::ReadMesh(A, Whole, Error), Cases[I].Value);
    }
    IFileManager::Get().Delete(*Temp);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuAnalyticTest, "Yohaku.Rendering.AnalyticProduct",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuAnalyticTest::RunTest(const FString &)
{
    FString IsolatedRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), IsolatedRoot))
    {
        AddInfo(TEXT("Analytic import fixtures require explicit isolated YohakuModelRoot"));
        return true;
    }
    const FString Fixtures = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/table-quality/fixtures"));
    for (const FString Variant : {TEXT("23834"), TEXT("23835")})
    {
        Yohaku::FAsset Asset;
        FString Error;
        TestTrue(TEXT("Import analytic product"), Yohaku::FLocalModels::Publish(Fixtures / Variant, Asset, Error));
        if (Asset.Id.IsEmpty()) { AddError(Error); continue; }
        Yohaku::FAsset Restored;
        TestTrue(TEXT("Resolve immutable analytic version"), Yohaku::FLocalModels::Resolve(Asset.Id, Asset.ManifestHash, Restored, Error));
        Yohaku::FGeneratedMesh Mesh;
        TestTrue(TEXT("Read mesh v2 under manifest v3"), Yohaku::FLocalModels::ReadMesh(Restored, Mesh, Error));
        TestTrue(TEXT("Collision covers complete analytic triangles"), Yohaku::FLocalModels::CoarseContainsSurface(Restored, Mesh));
        TestTrue(TEXT("Photo-estimated component disclosure retained"), Restored.QualitySummary.Contains(TEXT("推定")));
    }
    const FString AvFixture = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/av-quality/fixture"));
    Yohaku::FAsset Av;
    FString AvError;
    TestTrue(TEXT("Import AV structural recipe"), Yohaku::FLocalModels::Publish(AvFixture, Av, AvError));
    if (Av.Id.IsEmpty()) AddError(AvError);
    else
    {
        Yohaku::FAsset Restored;
        TestTrue(TEXT("Resolve AV immutable version"), Yohaku::FLocalModels::Resolve(Av.Id, Av.ManifestHash, Restored, AvError));
        TestTrue(TEXT("AV disclosure remains"), Restored.QualitySummary.Contains(TEXT("推定")));
    }
    for (const FString Field : {TEXT("imageHash"), TEXT("variantId"), TEXT("generator"), TEXT("settings")})
    {
        const FString Bad = IsolatedRoot / (TEXT("rejected-av-") + Field);
        IFileManager::Get().MakeDirectory(*Bad, true);
        FString Json; FFileHelper::LoadFileToString(Json, *(AvFixture / TEXT("manifest.json")));
        TSharedPtr<FJsonObject> Object; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        Object->SetStringField(Field, TEXT("invalid")); Json.Reset();
        FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json, *(Bad / TEXT("manifest.json")));
        Yohaku::FAsset Rejected;
        TestFalse(TEXT("Reject AV mismatch ") + Field, Yohaku::FLocalModels::Publish(Bad, Rejected, AvError));
    }
    Yohaku::FAsset Legacy;
    FString Error;
    TestTrue(TEXT("TripoSR v2 remains importable"), Yohaku::FLocalModels::Publish(
        FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/generation-status-fix/full-worker")), Legacy, Error));
    for (const FString Field : {TEXT("generator"), TEXT("settings"), TEXT("source"), TEXT("recipeHash")})
    {
        const FString Bad = IsolatedRoot / (TEXT("rejected-") + Field);
        IFileManager::Get().MakeDirectory(*Bad, true);
        FString Json;
        FFileHelper::LoadFileToString(Json, *(Fixtures / TEXT("23834/manifest.json")));
        TSharedPtr<FJsonObject> Object;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        Object->SetStringField(Field, TEXT("invalid"));
        Json.Reset();
        FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json, *(Bad / TEXT("manifest.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        Yohaku::FAsset Rejected;
        TestFalse(TEXT("Reject malformed analytic contract ") + Field, Yohaku::FLocalModels::Publish(Bad, Rejected, Error));
    }
    return true;
}
#endif
