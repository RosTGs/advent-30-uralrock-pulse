#pragma once
#include "CoreMinimal.h"
#include "Rhythm.h"
#include "LocalAudio.h"

struct FPulseSong
{
    FString Title, Audio, Folder, Digest, Error;
    LocalAudio::Clip Clip;
    PulseRhythm::Peaks Peaks;
    PulseRhythm::Chart Map;
    bool Draft=true,Legacy=false,Exercise=false;
    int32 Division=8;

    static TSharedPtr<FPulseSong> Load(const FString& Path,bool bChart);
    static TSharedPtr<FPulseSong> Practice(bool Chords=false);
    bool Save(const FString& Library);
    static FString ReadTitle(const FString& Folder);
};
