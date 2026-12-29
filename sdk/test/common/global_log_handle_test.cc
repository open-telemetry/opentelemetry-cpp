// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "opentelemetry/nostd/shared_ptr.h"
#include "opentelemetry/sdk/common/attribute_utils.h"
#include "opentelemetry/sdk/common/global_log_handler.h"
#include "opentelemetry/test_common/sdk/common/scoped_test_log_handler.h"

namespace
{

class CustomLogHandler : public opentelemetry::sdk::common::internal_log::LogHandler
{
public:
  void Handle(opentelemetry::sdk::common::internal_log::LogLevel level,
              const char *,
              int,
              const char *msg,
              const opentelemetry::sdk::common::AttributeMap &) noexcept override
  {
    if (level == opentelemetry::sdk::common::internal_log::LogLevel::Debug)
    {
      EXPECT_EQ(0, std::strncmp(msg, "Debug message", 13));
    }
    else if (level == opentelemetry::sdk::common::internal_log::LogLevel::Error)
    {
      EXPECT_EQ(0, std::strncmp(msg, "Error message", 13));
    }
    else if (level == opentelemetry::sdk::common::internal_log::LogLevel::Info)
    {
      EXPECT_EQ(0, std::strncmp(msg, "Info message", 12));
    }
    else if (level == opentelemetry::sdk::common::internal_log::LogLevel::Warning)
    {
      EXPECT_EQ(0, std::strncmp(msg, "Warning message", 15));
    }
    ++count;
  }

  size_t count = 0;
};

TEST(GlobalLogHandleTest, CustomLogHandler)
{
  using opentelemetry::sdk::common::internal_log::LogHandler;
  auto backup_log_handle =
      opentelemetry::sdk::common::internal_log::GlobalLogHandler::GetLogHandler();
  auto backup_log_level = opentelemetry::sdk::common::internal_log::GlobalLogHandler::GetLogLevel();

  auto custom_log_handler = opentelemetry::nostd::shared_ptr<LogHandler>(new CustomLogHandler{});
  opentelemetry::sdk::common::internal_log::GlobalLogHandler::SetLogHandler(custom_log_handler);
  auto before_count = static_cast<CustomLogHandler *>(custom_log_handler.get())->count;
  opentelemetry::sdk::common::AttributeMap attributes = {
      {"url", "https://opentelemetry.io/"}, {"content-length", 0}, {"content-type", "text/html"}};
  OTEL_INTERNAL_LOG_ERROR("Error message");
  OTEL_INTERNAL_LOG_DEBUG("Debug message. Headers:", attributes);
  EXPECT_EQ(before_count + 1, static_cast<CustomLogHandler *>(custom_log_handler.get())->count);

  opentelemetry::sdk::common::internal_log::GlobalLogHandler::SetLogLevel(
      opentelemetry::sdk::common::internal_log::LogLevel::Debug);
  OTEL_INTERNAL_LOG_ERROR("Error message");
  OTEL_INTERNAL_LOG_DEBUG("Debug message. Headers:", attributes);
  OTEL_INTERNAL_LOG_INFO("Info message");
  OTEL_INTERNAL_LOG_WARN("Warning message");
  EXPECT_EQ(before_count + 5, static_cast<CustomLogHandler *>(custom_log_handler.get())->count);

  opentelemetry::sdk::common::internal_log::GlobalLogHandler::SetLogLevel(
      opentelemetry::sdk::common::internal_log::LogLevel::None);
  OTEL_INTERNAL_LOG_ERROR("Error message");
  OTEL_INTERNAL_LOG_DEBUG("Debug message. Headers:", attributes);
  OTEL_INTERNAL_LOG_INFO("Info message");
  OTEL_INTERNAL_LOG_WARN("Warning message");
  EXPECT_EQ(before_count + 5, static_cast<CustomLogHandler *>(custom_log_handler.get())->count);

  opentelemetry::sdk::common::internal_log::GlobalLogHandler::SetLogHandler(backup_log_handle);
  opentelemetry::sdk::common::internal_log::GlobalLogHandler::SetLogLevel(backup_log_level);
}

#if OTEL_INTERNAL_LOG_LEVEL >= OTEL_INTERNAL_LOG_LEVEL_ERROR
TEST(GlobalLogHandleTest, LogException)
{
  using opentelemetry::sdk::common::internal_log::LogLevel;
  using opentelemetry::test_common::ScopedTestLogHandler;

  ScopedTestLogHandler handler(LogLevel::Error);
  OTEL_INTERNAL_LOG_EXCEPTION("[Component] Operation failed", "reason");
  auto entries = handler.Drain();
  ASSERT_EQ(1u, entries.size());
  EXPECT_EQ(LogLevel::Error, entries[0].level);
  EXPECT_EQ("[Component] Operation failed: reason", entries[0].msg);

  const std::string long_reason(5000, 'x');
  OTEL_INTERNAL_LOG_EXCEPTION("[Component] Operation failed", long_reason.c_str());
  entries = handler.Drain();
  ASSERT_EQ(1u, entries.size());
  EXPECT_EQ(0u, entries[0].msg.find("[Component] Operation failed: xxx"));
  EXPECT_LT(entries[0].msg.size(), long_reason.size());
}

TEST(GlobalLogHandleTest, LogExceptionHonorsLogLevel)
{
  using opentelemetry::sdk::common::internal_log::LogLevel;
  using opentelemetry::test_common::ScopedTestLogHandler;

  ScopedTestLogHandler handler(LogLevel::None);
  OTEL_INTERNAL_LOG_EXCEPTION("[Component] Operation failed", "reason");
  EXPECT_TRUE(handler.Drain().empty());
}
#endif

}  // namespace
