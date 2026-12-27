#include "Async/Fundamental/Scheduler.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"

/** エンジンは、Macのゲームでは計算の働き手を4本しか作らない（FGenericPlatformMisc::NumberOfWorkerThreadsToSpawn）。コアが余っているMacでは10本に増やす */
class FCitySmashModule : public FDefaultGameModuleImpl
{
	virtual void StartupModule() override
	{
		// 比べるとき用：-FewWorkers でエンジンのまま
		if (!IsRunningGame() || FPlatformMisc::NumberOfCores() < 12 || FParse::Param(FCommandLine::Get(), TEXT("FewWorkers"))) { return; }
		LowLevelTasks::FScheduler::Get().RestartWorkers(6, 4);
	}
};
IMPLEMENT_PRIMARY_GAME_MODULE(FCitySmashModule, CitySmash, "CitySmash");
