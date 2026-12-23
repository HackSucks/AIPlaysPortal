#include "stdafx.hpp"
#include "..\feature.hpp"
#include "..\sptlib-wrapper.hpp"
#include "thirdparty\json_spt_include.hpp"
#include "ent_list.hpp"
#include "ent_utils.hpp"
#include "ent_props.hpp"
#include "interfaces.hpp"
#include "tracing.hpp"
#include "playerio.hpp"
#include "signals.hpp"

#include <cstring>
#include <string>

// defined in ipc-spt.cpp
namespace ipc
{
	bool IsActive();
	void Send(const nlohmann::json& msg);
	void Register(const char* type, void (*callback)(const nlohmann::json&), bool blocking);
	bool Block(const char* type, int timeoutMsec);
} // namespace ipc

// Every TICKS_PER_STEP ticks: send state and, in lockstep, freeze until Python answers
class BobFeature : public FeatureWrapper<BobFeature>
{
public:
	void Handle(const nlohmann::json& msg);

protected:
	virtual void LoadFeature() override;

private:
	static const int TICKS_PER_STEP = 4;
	void OnTick(bool simulating);
	void OnRestore(void* thisptr);
	void SendState();

	bool lockstep = false;
	bool loading = false;
	int ticks = 0;
	int resetId = 0;
};

static BobFeature spt_bob;

static void BobMessage(const nlohmann::json& msg)
{
	spt_bob.Handle(msg);
}

void BobFeature::LoadFeature()
{
	if (!TickSignal.Works || !FinishRestoreSignal.Works)
		return;
	TickSignal.Connect(this, &BobFeature::OnTick);
	FinishRestoreSignal.Connect(this, &BobFeature::OnRestore);
	ipc::Register("reset", BobMessage, false);
	ipc::Register("act", BobMessage, true);
}

void BobFeature::Handle(const nlohmann::json& msg)
{
	if (msg.value("type", "") == "reset" || msg.value("reset", false))
	{
		lockstep = msg.value("lockstep", true);
		resetId = msg.value("id", 0);
		loading = true;
		std::string load = "load " + msg.value("save", std::string("bob_start"));
		EngineConCmd(load.c_str());
	}
	else
	{
		std::string cmds = msg.value("cmds", "");
		EngineConCmd(cmds.c_str());
	}
}

void BobFeature::OnRestore(void* thisptr)
{
	loading = false;
	ticks = 0;
}

void BobFeature::OnTick(bool simulating)
{
	if (!ipc::IsActive())
		lockstep = false; // so a new connection's "reset" gets through
	if (!simulating || loading || !ipc::IsActive())
		return;
	if (ticks++ % TICKS_PER_STEP != 0)
		return;
	SendState();
	// keep waiting while Python is connected: a slow load or save in another game
	// must not switch lockstep off, because "act" is only read while waiting for it
	while (lockstep && !ipc::Block("act", 60000))
	{
		if (!ipc::IsActive())
			lockstep = false;
	}
}

void BobFeature::SendState()
{
	Vector pos = spt_playerio.m_vecAbsOrigin.GetValue();
	Vector vel = spt_playerio.GetPlayerVelocity();
	QAngle ang = utils::GetPlayerEyeAngles();

	nlohmann::json msg;
	msg["type"] = "state";
	msg["reset_id"] = resetId;
	msg["pos"] = {pos.x, pos.y, pos.z};
	msg["vel"] = {vel.x, vel.y, vel.z};
	msg["ang"] = {ang.x, ang.y};
	msg["onground"] = (spt_playerio.m_fFlags.GetValue() & 1) != 0;

	// physics props (the cube, but also the radio and other clutter)
	msg["props"] = nlohmann::json::object();
	for (auto ent : utils::spt_clientEntList.GetEntList())
	{
		const char* name = utils::SptEntListClient::NetworkClassName(ent);
		if (!name || std::strcmp(name, "CPhysicsProp") != 0)
			continue;
		Vector p = ent->GetAbsOrigin();
		msg["props"][std::to_string(ent->GetRefEHandle().GetEntryIndex())] = {p.x, p.y, p.z};
	}
	msg["map"] = interfaces::_engine_client->GetLevelName();
	msg["gun"] = spt_tracing.ORIG_GetActiveWeapon && spt_tracing.GetActiveWeapon() != nullptr;

	// open or placed portals, wherever the game or Bob put them
	msg["portals"] = nlohmann::json::array();
	for (const auto& p : utils::spt_clientEntList.GetPortalList())
	{
		if (!p.isActivated)
			continue;
		nlohmann::json portal;
		portal["orange"] = p.isOrange;
		portal["open"] = p.isOpen;
		portal["pos"] = {p.pos.x, p.pos.y, p.pos.z};
		if (p.isOpen) // where walking into it comes out
			portal["exit"] = {p.linkedPos.x, p.linkedPos.y, p.linkedPos.z};
		msg["portals"].push_back(portal);
	}
	static utils::CachedField<int, "CBaseEntity", "m_iHealth", true> fHealth;
	auto serverPlayer = utils::spt_serverEntList.GetPlayer();
	msg["health"] = serverPlayer ? fHealth.GetValueOrDefault(serverPlayer, 100) : 100;

	// every object near the player, so Python can pick what matters without a new build
	msg["ents"] = nlohmann::json::array();
	for (auto ent : utils::spt_clientEntList.GetEntList())
	{
		const char* name = utils::SptEntListClient::NetworkClassName(ent);
		int index = ent->GetRefEHandle().GetEntryIndex();
		if (!name || index <= 1 || ent->IsDormant())
			continue;
		Vector mins, maxs;
		ent->GetRenderBoundsWorldspace(mins, maxs);
		Vector c = (mins + maxs) * 0.5f;
		if (c.DistTo(pos) < 1500)
			msg["ents"].push_back({index, name, c.x, c.y, c.z});
	}
	ipc::Send(msg);
}
