#pragma once

#include <AL/al.h>
#include <atomic>
#include <cstdint>

// Called on the audio service thread, except for the decoder's generation and drain markers.
class StreamQueueProbe
{
public:
	enum class Control { Start, Stop, Pause, Resume, Seek, Loop, ProviderReset };

	static void OpenTrace();
	static void CloseTrace();
	static bool TraceEnabled();

	explicit StreamQueueProbe(int stream) : m_stream(stream) {}
	void Observe(const ALuint *sources, int musicMode);
	void Reset(Control control, int musicMode);
	bool ObserveAfterPlay() const { return !m_playedChannels || m_gapSince[0] || m_gapSince[1]; }

	uint32_t DecoderGeneration() const { return m_generation.load(std::memory_order_relaxed); }
	void DecoderDrained(uint32_t generation);

private:
	bool IsDecoderDrained() const;

	int m_stream;
	unsigned m_playedChannels = 0;
	uint64_t m_gapSince[2]{};
	std::atomic<uint32_t> m_generation{1};
	std::atomic<uint32_t> m_drainedGeneration{0};
};
