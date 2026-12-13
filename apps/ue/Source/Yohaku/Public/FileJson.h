#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
namespace Yohaku
{
// Writes Text to Dest via a GUID temp file in the same directory + atomic replace
// (MoveFileExW with MOVEFILE_WRITE_THROUGH on Windows). On failure the temp file is
// removed and Error describes the failing step. The single implementation shared by
// every store that previously hand-rolled temp-file + MoveFileExW sequences.
bool WriteAtomic(const FString &Dest, const FString &Text, FString &Error, bool bReplace = true);

// Strict UTF-8 JSON file read: the file must be non-empty, at most MaxBytes, contain
// no NUL bytes, and survive a UTF-8 -> TCHAR -> UTF-8 round trip byte-identically
// (rejecting mojibake/truncation that a lossy decode would silently accept).
// Optionally returns the SHA-256 of the raw bytes. Returns false on any violation.
bool ReadJsonObjectFile(const FString &Path, int64 MaxBytes, TSharedPtr<FJsonObject> &Out, FString *Digest = nullptr);
// Same validation, returning the decoded text instead of a parsed object.
bool ReadStrictUtf8File(const FString &Path, int64 MaxBytes, FString &OutText, FString *Digest = nullptr);
} // namespace Yohaku
