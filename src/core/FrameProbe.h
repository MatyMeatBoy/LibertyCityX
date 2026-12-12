#pragma once

#ifdef __linux__
// Optional Linux diagnostic. The scope covers the game's Idle callback.
class FrameProbe
{
public:
	FrameProbe();
	~FrameProbe();
	void BeginGame();
	void EndGame();
	void EndAudio();
	void BeginPresent();
	void EndPresent();

private:
	bool active;
	uint64 beginNs = 0;
	uint64 gameBeginNs = 0;
	uint64 gameEndNs = 0;
	uint64 audioEndNs = 0;
	uint64 presentBeginNs = 0;
	uint64 presentEndNs = 0;
};
#endif
