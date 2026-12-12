#pragma once

#include "CoreMinimal.h"
#include "Engine/Engine.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundWaveProcedural.h"

/**
 * Tiny procedural synth for game cues (no sound assets): a list of voices (sine / square / saw / noise, with a
 * frequency sweep, exponential decay and an optional one-pole low-pass on noise) is rendered to 16-bit mono PCM
 * and played as a 2D USoundWaveProcedural. Callers keep the returned wave in a UPROPERTY so it is not collected
 * while it plays.
 */
namespace FpvSynth
{
	enum class EWave : uint8 { Sine, Square, Saw, Noise };

	struct FVoice
	{
		EWave Wave = EWave::Sine;
		/** Start / end frequency (Hz); the sweep is exponential. Ignored by noise. */
		float Freq0 = 440.0f;
		float Freq1 = 440.0f;
		/** Seconds from the start of the cue. */
		float Start = 0.0f;
		float Dur = 0.1f;
		float Gain = 0.5f;
		/** Exponential decay rate (1/s); 0 = flat. */
		float Decay = 6.0f;
		/** Noise low-pass amount: 1 = raw white noise, small = dark rumble. */
		float Tone = 1.0f;
	};

	inline FVoice Tone(float Freq, float Start, float Dur, float Gain, float Decay = 6.0f, EWave Wave = EWave::Sine)
	{
		FVoice V;
		V.Wave = Wave;
		V.Freq0 = V.Freq1 = Freq;
		V.Start = Start;
		V.Dur = Dur;
		V.Gain = Gain;
		V.Decay = Decay;
		return V;
	}

	inline FVoice Sweep(float F0, float F1, float Start, float Dur, float Gain, float Decay = 6.0f, EWave Wave = EWave::Sine)
	{
		FVoice V = Tone(F0, Start, Dur, Gain, Decay, Wave);
		V.Freq1 = F1;
		return V;
	}

	inline FVoice Noise(float Start, float Dur, float Gain, float Decay, float ToneAmount)
	{
		FVoice V;
		V.Wave = EWave::Noise;
		V.Start = Start;
		V.Dur = Dur;
		V.Gain = Gain;
		V.Decay = Decay;
		V.Tone = ToneAmount;
		return V;
	}

	inline USoundWaveProcedural* Play(UObject* Context, const TArray<FVoice>& Voices, float Volume)
	{
		if (!Context || !GEngine || !GEngine->UseSound() || IsRunningDedicatedServer() || Voices.Num() == 0)
		{
			return nullptr;
		}
		constexpr int32 Rate = 44100;
		float Length = 0.0f;
		for (const FVoice& V : Voices)
		{
			Length = FMath::Max(Length, V.Start + V.Dur);
		}
		const int32 Count = FMath::Clamp(static_cast<int32>(Length * Rate) + 64, 64, Rate * 4);
		TArray<float> Mix;
		Mix.SetNumZeroed(Count);
		FRandomStream Rng(static_cast<int32>(FPlatformTime::Cycles()));
		for (const FVoice& V : Voices)
		{
			const int32 S0 = FMath::Clamp(static_cast<int32>(V.Start * Rate), 0, Count - 1);
			const int32 N = FMath::Clamp(static_cast<int32>(V.Dur * Rate), 1, Count - S0);
			const float LogRatio = FMath::Loge(FMath::Max(V.Freq1, 1.0f) / FMath::Max(V.Freq0, 1.0f));
			double Phase = 0.0;
			float Lp = 0.0f;
			for (int32 i = 0; i < N; ++i)
			{
				const float T = static_cast<float>(i) / Rate;
				const float U = static_cast<float>(i) / N;
				const float Attack = FMath::Min(1.0f, static_cast<float>(i) / (0.003f * Rate));
				const float Release = FMath::Min(1.0f, static_cast<float>(N - i) / (0.010f * Rate));
				const float Env = Attack * Release * FMath::Exp(-V.Decay * T);
				float S = 0.0f;
				if (V.Wave == EWave::Noise)
				{
					const float White = Rng.FRandRange(-1.0f, 1.0f);
					Lp += FMath::Clamp(V.Tone, 0.01f, 1.0f) * (White - Lp);
					S = Lp * (V.Tone < 0.5f ? 1.0f / FMath::Sqrt(FMath::Max(V.Tone, 0.02f)) * 0.5f : 1.0f);
				}
				else
				{
					const float Freq = V.Freq0 * FMath::Exp(LogRatio * U);
					Phase += static_cast<double>(Freq) / Rate;
					const float Ph = static_cast<float>(Phase - FMath::FloorToDouble(Phase));
					switch (V.Wave)
					{
					case EWave::Square: S = Ph < 0.5f ? 0.7f : -0.7f; break;
					case EWave::Saw: S = (2.0f * Ph - 1.0f) * 0.7f; break;
					default: S = FMath::Sin(6.2831853f * Ph); break;
					}
				}
				Mix[S0 + i] += S * Env * V.Gain;
			}
		}
		TArray<int16> Pcm;
		Pcm.SetNumUninitialized(Count);
		for (int32 i = 0; i < Count; ++i)
		{
			// Soft clip so stacked voices never wrap.
			const float X = Mix[i];
			const float Y = X / (1.0f + FMath::Abs(X) * 0.6f);
			Pcm[i] = static_cast<int16>(FMath::Clamp(Y * 32767.0f, -32767.0f, 32767.0f));
		}
		USoundWaveProcedural* Wave = NewObject<USoundWaveProcedural>(Context);
		if (!Wave)
		{
			return nullptr;
		}
		Wave->SetSampleRate(Rate);
		Wave->NumChannels = 1;
		Wave->Duration = static_cast<float>(Count) / Rate;
		Wave->SoundGroup = SOUNDGROUP_Default;
		Wave->bLooping = false;
		Wave->QueueAudio(reinterpret_cast<const uint8*>(Pcm.GetData()), Pcm.Num() * sizeof(int16));
		UGameplayStatics::PlaySound2D(Context, Wave, Volume);
		return Wave;
	}
	/** Window pane shattering: bright crack transient, a spray of high glassy pings, then tinkling debris. */
	inline TArray<FVoice> GlassShatter()
	{
		TArray<FVoice> V;
		V.Add(Noise(0.0f, 0.05f, 0.85f, 40.0f, 1.0f));
		V.Add(Noise(0.0f, 0.35f, 0.45f, 9.0f, 0.75f));
		V.Add(Sweep(5200.0f, 3100.0f, 0.0f, 0.12f, 0.18f, 22.0f, EWave::Square));
		static const float Pings[] = { 3520.0f, 4410.0f, 2960.0f, 5280.0f, 3950.0f, 6100.0f, 3300.0f, 4700.0f, 2700.0f, 5600.0f, 4100.0f, 3150.0f };
		for (int32 i = 0; i < UE_ARRAY_COUNT(Pings); ++i)
		{
			const float T = 0.015f + i * 0.035f + (i % 3) * 0.012f;
			V.Add(Tone(Pings[i], T, 0.18f, 0.16f - i * 0.008f, 18.0f));
		}
		V.Add(Noise(0.12f, 0.45f, 0.12f, 6.0f, 0.9f));
		return V;
	}
}
