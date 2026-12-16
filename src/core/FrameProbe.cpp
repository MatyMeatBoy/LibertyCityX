#include "common.h"

#ifdef __linux__
#include "FrameProbe.h"
#include "Camera.h"
#include "Clock.h"
#include "CutsceneMgr.h"
#include "Frontend.h"
#include "ModelIndices.h"
#include "Pad.h"
#include "PlayerInfo.h"
#include "PlayerPed.h"
#include "Renderer.h"
#include "Script.h"
#include "Streaming.h"
#include "Timer.h"
#include "Vehicle.h"
#include "Weather.h"
#include "World.h"
#include "Zones.h"
#include "skeleton.h"

#include <inttypes.h>
#include <time.h>
#include <vector>

namespace {
constexpr size_t Capacity = 18000;

uint64 Now()
{
	timespec ts = {};
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return uint64(ts.tv_sec) * 1000000000 + uint64(ts.tv_nsec);
}

struct Sample {
	uint64 begin, game, audio, render, present, end;
	uint64 streaming, cdWait;
	uint64 streamRequest, streamEvict, streamLoad, streamModel, streamTxd, streamMakeSpace, streamDispatch;
	uint32 cdWaitCount;
	int32 streamPending;
	uint64 renderList, sceneDraw;
	uint64 frameBegin, effects, postFx, hud;
	float lodScale;
	uint64 presentEnd;
	uint32 collisionSteps, collisionChecks, collisionRollbacks;
	uint32 collisionEarlyRollbacks;
	int32 collisionBlockerType, collisionBlockerModel;
	uint32 gameMs, frame, logical, missionStepMs;
	float stepMs;
	bool paused, menu, cutscene, controls, mission, hasPlayer;
	int vehicle;
	uint32 lastVehicleContactMs;
	int contacts, accelerate, brake, steering;
	float vehicleHealth, impulse;
	CVector player{0, 0, 0};
	CVector facing{0, 0, 0};
	CVector velocity{0, 0, 0};
	CVector camera;
	int zone, level, weatherFrom, weatherTo, clockMinutes, weapon;
	float weatherBlend, rain, fog;
	uint32 weaponUseMask, explosionMask, explosionCount;
	uint64 renderedVehicles;
	int drivenVehicle, remoteVehicle;
	char district[9];
};

struct Trace {
	const char *path = getenv("RE3_FRAME_TRACE");
	const bool coverage = getenv("RE3_FRAME_COVERAGE") != nullptr;
	std::vector<Sample> samples;
	size_t rejected = 0;
	uint32 pendingExplosionMask = 0;
	uint32 pendingExplosionCount = 0;

	Trace()
	{
		if (!path || !*path)
			return;
		samples.reserve(Capacity);
		// Keep the selected backend's cap unless the diagnostic requests a comparison rate.
		const char *cap = getenv("RE3_TEST_CAP");
		if (cap && CMenuManager::m_PrefsFrameLimiter) {
			if (strcmp(cap, "60") == 0)
				RsGlobal.maxFPS = 60;
			else if (strcmp(cap, "30") == 0)
				RsGlobal.maxFPS = 30;
		}
	}

	~Trace()
	{
		if (samples.empty())
			return;
		FILE *file = fopen(path, "wx");
		if (!file) {
			perror("RE3_FRAME_TRACE");
			return;
		}
		fprintf(file, "# re3 frame trace v5\n");
		fprintf(file, "begin_ns,game_ns,audio_ns,render_ns,present_ns,end_ns,game_ms,"
				"frame,logical,step_ms,mission_step_ms,paused,menu,cutscene,controls,mission,player,vehicle,"
				"x,y,z,forward_x,forward_y,forward_z,camera_x,camera_y,camera_z,"
				"vehicle_vx,vehicle_vy,vehicle_vz,vehicle_health,vehicle_contact_ms,contacts,impulse,"
				"accelerate,brake,steering,stream_ns,cd_wait_ns,cd_wait_count,stream_pending,"
				"render_list_ns,scene_draw_ns,present_end_ns,collision_steps,collision_checks,collision_rollbacks,"
				"collision_early_rollbacks,collision_blocker_type,collision_blocker_model,"
				"stream_request_ns,stream_evict_ns,stream_load_ns,stream_model_ns,stream_txd_ns,stream_make_space_ns,stream_dispatch_ns,"
				"frame_begin_ns,effects_ns,postfx_ns,hud_ns,lod_scale");
		if (coverage)
			fputs(",zone,level,clock_minutes,weather_from,weather_to,weather_blend,rain,fog,weapon,weapon_use_mask,explosion_mask,explosion_count,stock_vehicle_render_mask,driven_vehicle,remote_vehicle,district", file);
		fputc('\n', file);
		for (const Sample &s : samples) {
			fprintf(file, "%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
					",%u,%u,%u,%.4f,%u,%d,%d,%d,%d,%d,%d,%d,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f"
					",%.6f,%.6f,%.6f,%.4f,%u,%d,%.6f,%d,%d,%d,%" PRIu64 ",%" PRIu64 ",%u,%d"
					",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%u,%u,%u,%u,%d,%d"
					",%" PRIu64 ",%" PRIu64 ",%" PRIu64,
					uint64_t(s.begin), uint64_t(s.game), uint64_t(s.audio), uint64_t(s.render),
					uint64_t(s.present), uint64_t(s.end), s.gameMs, s.frame, s.logical, s.stepMs, s.missionStepMs,
					s.paused, s.menu, s.cutscene, s.controls, s.mission, s.hasPlayer, s.vehicle,
					s.player.x, s.player.y, s.player.z, s.facing.x, s.facing.y, s.facing.z,
					s.camera.x, s.camera.y, s.camera.z,
					s.velocity.x, s.velocity.y, s.velocity.z, s.vehicleHealth, s.lastVehicleContactMs,
					s.contacts, s.impulse, s.accelerate, s.brake, s.steering,
					uint64_t(s.streaming), uint64_t(s.cdWait), s.cdWaitCount, s.streamPending,
					uint64_t(s.renderList), uint64_t(s.sceneDraw), uint64_t(s.presentEnd),
					s.collisionSteps, s.collisionChecks, s.collisionRollbacks, s.collisionEarlyRollbacks,
					s.collisionBlockerType, s.collisionBlockerModel,
					uint64_t(s.streamRequest), uint64_t(s.streamEvict), uint64_t(s.streamLoad));
			fprintf(file, ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64,
					uint64_t(s.streamModel), uint64_t(s.streamTxd), uint64_t(s.streamMakeSpace), uint64_t(s.streamDispatch));
			fprintf(file, ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64,
					uint64_t(s.frameBegin), uint64_t(s.effects), uint64_t(s.postFx), uint64_t(s.hud));
			fprintf(file, ",%.3f", s.lodScale);
			if (coverage)
				fprintf(file, ",%d,%d,%d,%d,%d,%.5f,%.5f,%.5f,%d,%u,%u,%u,%" PRIu64 ",%d,%d,%s",
					s.zone, s.level, s.clockMinutes, s.weatherFrom, s.weatherTo,
					s.weatherBlend, s.rain, s.fog, s.weapon, s.weaponUseMask,
					s.explosionMask, s.explosionCount, uint64_t(s.renderedVehicles),
					s.drivenVehicle, s.remoteVehicle, s.district);
			fputc('\n', file);
		}
		fprintf(file, "# samples=%zu rejected=%zu cap=%d\n", samples.size(), rejected, RsGlobal.maxFPS);
		if (ferror(file))
			fputs("RE3_FRAME_TRACE: write failed\n", stderr);
		if (fclose(file) != 0)
			perror("RE3_FRAME_TRACE");
	}
};

Trace &GetTrace()
{
	static Trace trace;
	return trace;
}
}

thread_local FrameProbe *FrameProbe::current = nullptr;

bool FrameProbe::IsCoverageEnabled()
{
	return current && current->coverageEnabled;
}

void FrameProbe::RecordPlayerWeapon(unsigned type)
{
	if (IsCoverageEnabled() && type < 32)
		current->weaponUseMask |= uint32(1) << type;
}

void FrameProbe::RecordExplosion(unsigned type)
{
	// Keyboard cheats can create explosions between two Idle callbacks.
	Trace &trace = GetTrace();
	if (trace.coverage && trace.samples.capacity() && type < 32) {
		trace.pendingExplosionMask |= uint32(1) << type;
		++trace.pendingExplosionCount;
	}
}

void FrameProbe::RecordRenderedVehicle(int model)
{
	static_assert(MI_FIRST_VEHICLE == 90 && MI_GHOST - MI_FIRST_VEHICLE < 64,
		"coverage mask must match the stock vehicle catalogue");
	if (IsCoverageEnabled() && model >= MI_FIRST_VEHICLE && model <= MI_GHOST)
		current->renderedVehicles |= uint64(1) << (model - MI_FIRST_VEHICLE);
}

void FrameProbe::RecordPlayerCollision(int planned, int tested, const CEntity *blockingEntity)
{
	if (current && planned > 0 && tested >= 0) {
		current->collisionSteps += planned;
		current->collisionChecks += tested;
		if (blockingEntity) {
			current->collisionRollbacks++;
			current->collisionEarlyRollbacks += tested < planned;
			current->collisionBlockerType = blockingEntity->GetType();
			current->collisionBlockerModel = blockingEntity->GetModelIndex();
		}
	}
}

FrameProbe::Section::Section(Phase phase) : probe(current), phase(phase)
{
	if (probe)
		start = Now();
}

FrameProbe::Section::~Section()
{
	if (!probe)
		return;
	const uint64 elapsed = Now() - start;
	switch (phase) {
	case Phase::Streaming:
		probe->streamingNs += elapsed;
		probe->streamPending = CStreaming::ms_numModelsRequested;
		break;
	case Phase::StreamRequest:
		probe->streamRequestNs += elapsed;
		break;
	case Phase::StreamEvict:
		probe->streamEvictNs += elapsed;
		break;
	case Phase::StreamLoad:
		probe->streamLoadNs += elapsed;
		break;
	case Phase::StreamModel:
		probe->streamModelNs += elapsed;
		break;
	case Phase::StreamTxd:
		probe->streamTxdNs += elapsed;
		break;
	case Phase::StreamMakeSpace:
		probe->streamMakeSpaceNs += elapsed;
		break;
	case Phase::StreamDispatch:
		probe->streamDispatchNs += elapsed;
		break;
	case Phase::CdWait:
		probe->cdWaitNs += elapsed;
		++probe->cdWaitCount;
		break;
	case Phase::RenderList:
		probe->renderListNs += elapsed;
		break;
	case Phase::SceneDraw:
		probe->sceneDrawNs += elapsed;
		break;
	case Phase::FrameBegin:
		probe->frameBeginNs += elapsed;
		break;
	case Phase::Effects:
		probe->effectsNs += elapsed;
		break;
	case Phase::PostFx:
		probe->postFxNs += elapsed;
		break;
	case Phase::Hud:
		probe->hudNs += elapsed;
		break;
	}
}

FrameProbe::FrameProbe() : active(GetTrace().samples.capacity() != 0)
{
	if (active) {
		coverageEnabled = GetTrace().coverage;
		previous = current;
		current = this;
		beginNs = Now();
	}
}

void FrameProbe::BeginGame()
{
	if (active)
		gameBeginNs = Now();
}

void FrameProbe::EndGame()
{
	if (active)
		gameEndNs = Now();
}

void FrameProbe::EndAudio()
{
	if (active && gameEndNs)
		audioEndNs = Now();
}

void FrameProbe::BeginPresent()
{
	if (active && audioEndNs)
		presentBeginNs = Now();
}

void FrameProbe::EndPresent()
{
	if (presentBeginNs)
		presentEndNs = Now();
}

FrameProbe::~FrameProbe()
{
	if (!active)
		return;
	current = previous;
	const uint64 end = Now();
	Trace &trace = GetTrace();
	if (trace.samples.size() == Capacity) {
		trace.rejected++;
		return;
	}
	Sample s = {};
	s.begin = beginNs;
	s.end = end;
	s.game = gameEndNs ? gameEndNs - gameBeginNs : 0;
	s.audio = audioEndNs ? audioEndNs - gameEndNs : 0;
	s.render = presentBeginNs ? presentBeginNs - audioEndNs : 0;
	s.present = presentEndNs ? presentEndNs - presentBeginNs : 0;
	s.presentEnd = presentEndNs;
	s.collisionSteps = collisionSteps;
	s.collisionChecks = collisionChecks;
	s.collisionRollbacks = collisionRollbacks;
	s.collisionEarlyRollbacks = collisionEarlyRollbacks;
	s.collisionBlockerType = collisionBlockerType;
	s.collisionBlockerModel = collisionBlockerModel;
	s.streaming = streamingNs;
	s.streamRequest = streamRequestNs;
	s.streamEvict = streamEvictNs;
	s.streamLoad = streamLoadNs;
	s.streamModel = streamModelNs;
	s.streamTxd = streamTxdNs;
	s.streamMakeSpace = streamMakeSpaceNs;
	s.streamDispatch = streamDispatchNs;
	s.frameBegin = frameBeginNs;
	s.effects = effectsNs;
	s.postFx = postFxNs;
	s.hud = hudNs;
	s.lodScale = CRenderer::GetLodDistScale();
	s.cdWait = cdWaitNs;
	s.cdWaitCount = cdWaitCount;
	s.streamPending = streamPending;
	s.renderList = renderListNs;
	s.sceneDraw = sceneDrawNs;
	s.gameMs = CTimer::GetTimeInMilliseconds();
	s.frame = CTimer::GetFrameCounter();
#ifdef FIX_BUGS
	s.logical = CTimer::GetLogicalFrameCounter();
#endif
	s.stepMs = CTimer::GetTimeStepInSeconds() * 1000;
	s.missionStepMs = CTimer::GetMissionTimeStepInMilliseconds();
	s.paused = CTimer::GetIsPaused();
	s.menu = FrontEndMenuManager.m_bMenuActive;
	s.cutscene = CCutsceneMgr::IsCutsceneProcessing();
	CPad *pad = CPad::GetPad(0);
	s.controls = !pad->ArePlayerControlsDisabled();
	s.mission = CTheScripts::IsPlayerOnAMission();
	CPed *ped = FindPlayerPed();
	s.hasPlayer = ped != nil;
	CVehicle *vehicle = ped ? FindPlayerVehicle() : nil;
	s.vehicle = vehicle ? vehicle->GetModelIndex() : -1;
	CEntity *player = vehicle ? static_cast<CEntity *>(vehicle) : static_cast<CEntity *>(ped);
	if (player) {
		s.player = player->GetPosition();
		s.facing = player->GetForward();
	}
	if (vehicle) {
		s.velocity = vehicle->GetMoveSpeed();
		s.vehicleHealth = vehicle->m_fHealth;
		s.lastVehicleContactMs = vehicle->m_nLastTimeCollided;
		s.contacts = vehicle->m_nCollisionRecords;
		s.impulse = vehicle->m_fDamageImpulse;
		s.accelerate = pad->GetAccelerate();
		s.brake = pad->GetBrake();
		s.steering = pad->GetSteeringLeftRight();
	}
	s.camera = TheCamera.GetPosition();
	if (trace.coverage) {
		CZone *zone = player ? CTheZones::FindSmallestZonePosition(&s.player) : nil;
		s.zone = int(CTheZones::GetIndexForZonePointer(zone));
		while (zone && zone->type == ZONE_INFO)
			zone = zone->parent;
		if (zone)
			for (size_t i = 0; i < sizeof(zone->name) && zone->name[i]; ++i) {
				const char ch = zone->name[i];
				const bool ascii = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
					(ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
				s.district[i] = ascii ? ch : '_';
			}
		s.level = player ? CTheZones::GetLevelFromPosition(&s.player) : CGame::currLevel;
		s.clockMinutes = CClock::GetHours() * 60 + CClock::GetMinutes();
		s.weatherFrom = CWeather::OldWeatherType;
		s.weatherTo = CWeather::NewWeatherType;
		s.weatherBlend = CWeather::InterpolationValue;
		s.rain = CWeather::Rain;
		s.fog = CWeather::Foggyness;
		s.weapon = ped ? ped->GetWeapon()->m_eWeaponType : -1;
		s.weaponUseMask = weaponUseMask;
		s.explosionMask = trace.pendingExplosionMask;
		s.explosionCount = trace.pendingExplosionCount;
		trace.pendingExplosionMask = 0;
		trace.pendingExplosionCount = 0;
		s.renderedVehicles = renderedVehicles;
		s.drivenVehicle = vehicle && vehicle->pDriver == ped ? s.vehicle : -1;
		const CVehicle *remote = ped ? CWorld::Players[CWorld::PlayerInFocus].m_pRemoteVehicle : nil;
		s.remoteVehicle = remote ? remote->GetModelIndex() : -1;
	}
	trace.samples.push_back(s);
}
#endif
