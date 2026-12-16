#pragma once

#ifdef __linux__
class CEntity;

// Optional Linux diagnostic. The scope covers the game's Idle callback.
class FrameProbe
{
public:
	enum class Phase {
		Streaming, StreamRequest, StreamEvict, StreamLoad, CdWait, RenderList, SceneDraw,
		StreamModel, StreamTxd, StreamMakeSpace, StreamDispatch,
		FrameBegin, Effects, PostFx, Hud
	};
	class Section
	{
	public:
		explicit Section(Phase phase);
		~Section();
		Section(const Section &) = delete;
		Section &operator=(const Section &) = delete;

	private:
		FrameProbe *probe;
		Phase phase;
		uint64 start = 0;
	};

	FrameProbe();
	~FrameProbe();
	void BeginGame();
	void EndGame();
	void EndAudio();
	void BeginPresent();
	void EndPresent();
	static void RecordPlayerCollision(int planned, int tested, const CEntity *blockingEntity);
	static bool IsCoverageEnabled();
	static void RecordPlayerWeapon(unsigned type);
	static void RecordExplosion(unsigned type);
	static void RecordRenderedVehicle(int model);

private:
	static thread_local FrameProbe *current;
	FrameProbe *previous = nullptr;
	bool active;
	bool coverageEnabled = false;
	uint64 beginNs = 0;
	uint64 gameBeginNs = 0;
	uint64 gameEndNs = 0;
	uint64 audioEndNs = 0;
	uint64 presentBeginNs = 0;
	uint64 presentEndNs = 0;
	uint64 streamingNs = 0;
	uint64 streamRequestNs = 0;
	uint64 streamEvictNs = 0;
	uint64 streamLoadNs = 0;
	uint64 streamModelNs = 0;
	uint64 streamTxdNs = 0;
	uint64 streamMakeSpaceNs = 0;
	uint64 streamDispatchNs = 0;
	uint64 cdWaitNs = 0;
	uint32 cdWaitCount = 0;
	int32 streamPending = 0;
	uint64 renderListNs = 0;
	uint64 sceneDrawNs = 0;
	uint64 frameBeginNs = 0, effectsNs = 0, postFxNs = 0, hudNs = 0;
	uint32 collisionSteps = 0;
	uint32 collisionChecks = 0;
	uint32 collisionRollbacks = 0;
	uint32 collisionEarlyRollbacks = 0;
	int32 collisionBlockerType = 0;
	int32 collisionBlockerModel = -1;
	uint32 weaponUseMask = 0;
	uint64 renderedVehicles = 0;
};
#endif
