#include "stdafx.hpp"
#include "..\feature.hpp"
#include "thirdparty\json_spt_include.hpp"
#include "ent_utils.hpp"
#include "playerio.hpp"
#include "signals.hpp"

// defined in ipc-spt.cpp
namespace ipc
{
	bool IsActive();
	void Send(const nlohmann::json& msg);
} // namespace ipc

// Streams player state to the IPC client once per simulated tick
class BobFeature : public FeatureWrapper<BobFeature>
{
protected:
	virtual void LoadFeature() override;

private:
	void OnTick(bool simulating);
	int tick = 0;
};

static BobFeature spt_bob;

void BobFeature::LoadFeature()
{
	if (TickSignal.Works)
		TickSignal.Connect(this, &BobFeature::OnTick);
}

void BobFeature::OnTick(bool simulating)
{
	if (!simulating || !ipc::IsActive())
		return;

	Vector pos = spt_playerio.m_vecAbsOrigin.GetValue();
	Vector vel = spt_playerio.GetPlayerVelocity();
	QAngle ang = utils::GetPlayerEyeAngles();

	nlohmann::json msg;
	msg["type"] = "state";
	msg["tick"] = tick++;
	msg["pos"] = {pos.x, pos.y, pos.z};
	msg["vel"] = {vel.x, vel.y, vel.z};
	msg["ang"] = {ang.x, ang.y};
	msg["onground"] = (spt_playerio.m_fFlags.GetValue() & 1) != 0;
	ipc::Send(msg);
}
