#include"ll_moe_log/LL_MOE_LOG.h"
namespace LL_M
{
    std::shared_ptr<spdlog::logger> LL_MOE_LOG::moe_corelogger;
    std::shared_ptr<spdlog::logger> LL_MOE_LOG::moe_clientLogger;
    bool LL_MOE_LOG::logs_enabled = true;  // 默认启用日志

    void LL_MOE_LOG::LL_MOE_Init()
    {
        spdlog::set_pattern("%^[%T] %n: %v%$");
        moe_corelogger = spdlog::stdout_color_mt("LL_MOE_CORE");
        moe_corelogger->set_level(spdlog::level::trace);
        moe_clientLogger = spdlog::stdout_color_mt("LL_MOE_APP");
        moe_clientLogger->set_level(spdlog::level::trace);
    }

    void LL_MOE_LOG::DisableAllLogs()
    {
        logs_enabled = false;
        if (moe_corelogger) moe_corelogger->set_level(spdlog::level::off);
        if (moe_clientLogger) moe_clientLogger->set_level(spdlog::level::off);
    }

    void LL_MOE_LOG::EnableAllLogs()
    {
        logs_enabled = true;
        if (moe_corelogger) moe_corelogger->set_level(spdlog::level::trace);
        if (moe_clientLogger) moe_clientLogger->set_level(spdlog::level::trace);
    }

    void LL_MOE_LOG::SetLogLevel(spdlog::level::level_enum level)
    {
        if (!logs_enabled) return;

        if (moe_corelogger) moe_corelogger->set_level(level);
        if (moe_clientLogger) moe_clientLogger->set_level(level);
    }

    void LL_MOE_LOG::SetCoreLogLevel(spdlog::level::level_enum level)
    {
        if (!logs_enabled) return;
        if (moe_corelogger) moe_corelogger->set_level(level);
    }

    void LL_MOE_LOG::SetClientLogLevel(spdlog::level::level_enum level)
    {
        if (!logs_enabled) return;
        if (moe_clientLogger) moe_clientLogger->set_level(level);
    }
}