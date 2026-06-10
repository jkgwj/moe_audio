#pragma once
#include "spdlog/spdlog.h"
#include "spdlog/sinks/stdout_color_sinks.h"

namespace LL_M
{
 	class LL_MOE_LOG
 {
 public:
     LL_MOE_LOG() {}
     ~LL_MOE_LOG() {}

     static void LL_MOE_Init();

     // 关闭日志接口
     static void DisableAllLogs();
     // 启用日志接口
     static void EnableAllLogs();
     // 设置日志级别
     static void SetLogLevel(spdlog::level::level_enum level);
     // 设置特定日志器级别
     static void SetCoreLogLevel(spdlog::level::level_enum level);
     static void SetClientLogLevel(spdlog::level::level_enum level);

     inline static std::shared_ptr<spdlog::logger>& GetCoreLogger() { return moe_corelogger; }
     inline static std::shared_ptr<spdlog::logger>& GetClientLogger() { return moe_clientLogger; }

 private:
     static std::shared_ptr<spdlog::logger> moe_corelogger;
     static std::shared_ptr<spdlog::logger> moe_clientLogger;
     static bool logs_enabled;//启用标志
 };

}


#define LL_MOE_CORE_DEBUG(...)    ::LL_M::LL_MOE_LOG::GetCoreLogger()->debug(__VA_ARGS__)
#define LL_MOE_CORE_ERROR(...)    ::LL_M::LL_MOE_LOG::GetCoreLogger()->error(__VA_ARGS__)
#define LL_MOE_CORE_WARN(...)     ::LL_M::LL_MOE_LOG::GetCoreLogger()->warn(__VA_ARGS__)
#define LL_MOE_CORE_INFO(...)     ::LL_M::LL_MOE_LOG::GetCoreLogger()->info(__VA_ARGS__)
#define LL_MOE_CORE_TRACE(...)    ::LL_M::LL_MOE_LOG::GetCoreLogger()->trace(__VA_ARGS__)
#define LL_MOE_CORE_FATAL(...)    ::LL_M::LL_MOE_LOG::GetCoreLogger()->fatal(__VA_ARGS__)

#define LL_MOE_DEBUG(...)         ::LL_M::LL_MOE_LOG::GetClientLogger()->debug(__VA_ARGS__)
#define LL_MOE_ERROR(...)         ::LL_M::LL_MOE_LOG::GetClientLogger()->error(__VA_ARGS__)
#define LL_MOE_WARN(...)          ::LL_M::LL_MOE_LOG::GetClientLogger()->warn(__VA_ARGS__)
#define LL_MOE_INFO(...)          ::LL_M::LL_MOE_LOG::GetClientLogger()->info(__VA_ARGS__)
#define LL_MOE_TRACE(...)         ::LL_M::LL_MOE_LOG::GetClientLogger()->trace(__VA_ARGS__)
#define LL_MOE_FATAL(...)         ::LL_M::LL_MOE_LOG::GetClientLogger()->fatal(__VA_ARGS__)
								  
// 日志控制宏                                            
#define LL_MOE_LOG_DISABLE()                             ::LL_M::LL_MOE_LOG::DisableAllLogs()
#define LL_MOE_LOG_ENABLE()                              ::LL_M::LL_MOE_LOG::EnableAllLogs()
#define LL_MOE_LOG_SET_LEVEL(level)                      ::LL_M::LL_MOE_LOG::SetLogLevel(level)
#define LL_MOE_LOG_SET_CORE_LEVEL(level)                 ::LL_M::LL_MOE_LOG::SetCoreLogLevel(level)
#define LL_MOE_LOG_SET_APP_LEVEL(level)                  ::LL_M::LL_MOE_LOG::SetClientLogLevel(level)

// 日志级别常量宏
#define LL_MOE_LOG_TRACE                                 spdlog::level::trace
#define LL_MOE_LOG_DEBUG                                 spdlog::level::debug
#define LL_MOE_LOG_INFO                                  spdlog::level::info
#define LL_MOE_LOG_WARN                                  spdlog::level::warn
#define LL_MOE_LOG_ERROR                                 spdlog::level::err
#define LL_MOE_LOG_FATAL                                 spdlog::level::critical
#define LL_MOE_LOG_OFF                                   spdlog::level::off

