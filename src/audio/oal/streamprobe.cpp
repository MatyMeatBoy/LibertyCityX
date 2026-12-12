#include "common.h"

#ifdef AUDIO_OAL
#include "streamprobe.h"

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

struct QueueState
{
	ALint state[2]{};
	ALint queued[2]{};
	ALint processed[2]{};
};

struct Sample
{
	uint64_t timeNs;
	uint64_t gapNs;
	int stream;
	int musicMode;
	const char *event;
	unsigned channels;
	bool drained;
	QueueState queue;
};

constexpr size_t Capacity = 36000;
const char *tracePath;
std::vector<Sample> samples;
size_t dropped;

uint64_t NowNs()
{
	return std::chrono::duration_cast<std::chrono::nanoseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Record(const Sample &sample)
{
	if (samples.size() == Capacity)
		++dropped;
	else
		samples.push_back(sample);
}

const char *ControlName(StreamQueueProbe::Control control)
{
	using Control = StreamQueueProbe::Control;
	switch (control) {
	case Control::Start: return "start";
	case Control::Stop: return "stop";
	case Control::Pause: return "pause";
	case Control::Resume: return "resume";
	case Control::Seek: return "seek";
	case Control::Loop: return "loop";
	case Control::ProviderReset: return "provider_reset";
	}
	return "";
}

const char *SourceState(ALint state)
{
	switch (state) {
	case AL_INITIAL: return "initial";
	case AL_PLAYING: return "playing";
	case AL_PAUSED: return "paused";
	case AL_STOPPED: return "stopped";
	default: return "";
	}
}

} // namespace

void StreamQueueProbe::OpenTrace()
{
	const char *path = std::getenv("RE3_OPENAL_STREAM_TRACE");
	if (path && *path) {
		samples.reserve(Capacity);
		tracePath = path;
	}
}

bool StreamQueueProbe::TraceEnabled()
{
	return tracePath != nullptr;
}

void StreamQueueProbe::CloseTrace()
{
	if (!tracePath)
		return;
	FILE *file = std::fopen(tracePath, "wx");
	if (!file) {
		std::perror("RE3_OPENAL_STREAM_TRACE");
	} else {
		std::fputs("# re3 OpenAL stream trace v1\n"
		           "time_ns,stream,music_mode,event,channels,gap_ns,decoder_drained,"
		           "left_state,right_state,left_queued,right_queued,left_processed,right_processed\n", file);
		for (const auto &s : samples)
			std::fprintf(file, "%" PRIu64 ",%d,%d,%s,%u,%" PRIu64 ",%d,%s,%s,%d,%d,%d,%d\n",
			             s.timeNs, s.stream, s.musicMode, s.event, s.channels, s.gapNs, s.drained,
			             SourceState(s.queue.state[0]), SourceState(s.queue.state[1]),
			             s.queue.queued[0], s.queue.queued[1], s.queue.processed[0], s.queue.processed[1]);
		std::fprintf(file, "# samples=%zu dropped=%zu\n", samples.size(), dropped);
		if (std::ferror(file))
			std::fputs("RE3_OPENAL_STREAM_TRACE: write failed\n", stderr);
		if (std::fclose(file) != 0)
			std::perror("RE3_OPENAL_STREAM_TRACE");
	}
	tracePath = nullptr;
	samples.clear();
	dropped = 0;
}

void StreamQueueProbe::DecoderDrained(uint32_t generation)
{
	// Ignore stale results from work that started before a seek or source change.
	auto previous = m_drainedGeneration.load(std::memory_order_relaxed);
	while (previous < generation &&
	       !m_drainedGeneration.compare_exchange_weak(previous, generation, std::memory_order_relaxed)) {}
}

bool StreamQueueProbe::IsDecoderDrained() const
{
	return m_drainedGeneration.load(std::memory_order_relaxed) == DecoderGeneration();
}

void StreamQueueProbe::Reset(Control control, int musicMode)
{
	const uint64_t now = NowNs();
	const bool drained = IsDecoderDrained();
	unsigned channels = 0;
	uint64_t gapNs = 0;
	for (int i = 0; i < 2; ++i) {
		if (m_gapSince[i]) {
			channels |= 1u << i;
			gapNs = std::max(gapNs, now - m_gapSince[i]);
			m_gapSince[i] = 0;
		}
	}
	if (channels)
		Record({now, gapNs, m_stream, musicMode, drained ? "decoder_drained" : "gap_interrupted",
		        channels, drained, {}});
	Record({now, 0, m_stream, musicMode, ControlName(control), 0, drained, {}});
	m_playedChannels = 0;
	if (control != Control::Pause && control != Control::Resume)
		m_generation.fetch_add(1, std::memory_order_relaxed);
}

void StreamQueueProbe::Observe(const ALuint *sources, int musicMode)
{
	Sample sample{NowNs(), 0, m_stream, musicMode, "queue", 0, IsDecoderDrained(), {}};
	for (int i = 0; i < 2; ++i) {
		alGetSourcei(sources[i], AL_BUFFERS_QUEUED, &sample.queue.queued[i]);
		alGetSourcei(sources[i], AL_BUFFERS_PROCESSED, &sample.queue.processed[i]);
		alGetSourcei(sources[i], AL_SOURCE_STATE, &sample.queue.state[i]);
		if (sample.queue.state[i] == AL_STOPPED && sample.queue.processed[i] < sample.queue.queued[i])
			alGetSourcei(sources[i], AL_BUFFERS_PROCESSED, &sample.queue.processed[i]);
	}
	unsigned recovered = 0;
	uint64_t gapNs = 0;
	for (int i = 0; i < 2; ++i) {
		const unsigned channel = 1u << i;
		const auto state = sample.queue.state[i];
		if (state == AL_PLAYING) {
			m_playedChannels |= channel;
			if (m_gapSince[i]) {
				recovered |= channel;
				gapNs = std::max(gapNs, sample.timeNs - m_gapSince[i]);
				m_gapSince[i] = 0;
			}
		} else if (state == AL_STOPPED && (m_playedChannels & channel) && !m_gapSince[i] &&
		           sample.queue.queued[i] <= sample.queue.processed[i]) {
			m_gapSince[i] = sample.timeNs;
		}
		if (m_gapSince[i])
			sample.channels |= channel;
	}
	// A stopped source can also be the end of a stream. Count an underrun only
	// when that channel plays again before an intentional playback transition.
	if (recovered) {
		sample.event = "underrun";
		sample.channels = recovered;
		sample.gapNs = gapNs;
	}
	Record(sample);
}

#endif
