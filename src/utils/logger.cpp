// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "utils/backtrace.h"
#include "utils/datetime.h"
#include "utils/debug.h"
#include "utils/io_utils.h"
#include "utils/logger.h"
#include "utils/rt_logger.h"
#include "utils/threads.h"
#include "utils/user_directories.h"
#include "utils/utf8_string.h"

#include <QtLogging>

#include <juce_core/juce_core.h>
#include <spdlog/pattern_formatter.h>
#include <spdlog/sinks/ansicolor_sink.h>
#include <spdlog/sinks/msvc_sink.h>
#include <spdlog/sinks/ringbuffer_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

namespace zrythm::utils
{

// Opaque definition of SpdlogApi::Logger -- fully hidden from the header.
struct detail::SpdlogApi::Logger
{
  std::shared_ptr<spdlog::logger> spd_logger;
  std::filesystem::path           log_file_path;
  bool                            for_testing = false;
};

detail::SpdlogApi::~SpdlogApi ()
{
  // Parks the realtime log consumer so it cannot forward into the
  // logger being destroyed
  set_rt_log_consumer_paused (true);

  auto * p = logger_.exchange (nullptr, std::memory_order_acq_rel);
  delete p;
}

// Prints backtraces on errors, breaks into debugger or aborts on criticals.
class ErrorHandlingSink : public spdlog::sinks::base_sink<std::mutex>
{
public:
  ErrorHandlingSink (bool break_on_error) : break_on_error_ (break_on_error) { }

protected:
  void sink_it_ (const spdlog::details::log_msg &msg) override
  {
    if (msg.level >= spdlog::level::err)
      {
        auto bt = utils::Backtrace ().get_backtrace ("", 32, false);
        if (!juce::Process::isRunningUnderDebugger ())
          {
            fmt::println (stderr, "Backtrace:\n{}", bt);
          }

        if (break_on_error_)
          {
            if (juce::Process::isRunningUnderDebugger ())
              {
                DEBUG_BREAK ();
              }
            else
              {
                abort ();
              }
          }

        if (msg.level >= spdlog::level::critical)
          {
            fmt::println (stderr, "Critical error, exiting...");
            exit (EXIT_FAILURE);
          }
      }
  }

  void flush_ () override { }

private:
  bool break_on_error_ = false;
};

static spdlog::level::level_enum
to_spdlog_level (LogLevel level)
{
  switch (level)
    {
    case LogLevel::Trace:
      return spdlog::level::trace;
    case LogLevel::Debug:
      return spdlog::level::debug;
    case LogLevel::Info:
      return spdlog::level::info;
    case LogLevel::Warning:
      return spdlog::level::warn;
    case LogLevel::Error:
      return spdlog::level::err;
    case LogLevel::Critical:
      return spdlog::level::critical;
    }
  std::unreachable ();
}

namespace
{
class ThreadNameFormatter : public spdlog::custom_flag_formatter
{
public:
  void format (
    const spdlog::details::log_msg &,
    const std::tm &,
    spdlog::memory_buf_t &dest) override
  {
    thread_local const std::string name = get_current_thread_name ();
    dest.append (name.data (), name.data () + name.size ());
  }

  std::unique_ptr<spdlog::custom_flag_formatter> clone () const override
  {
    return std::make_unique<ThreadNameFormatter> ();
  }
};
} // namespace

static void
set_sink_pattern (auto &sink, bool with_date)
{
  auto formatter = std::make_unique<spdlog::pattern_formatter> ();
  formatter->add_flag<ThreadNameFormatter> ('@');

#ifdef _WIN32
#  define FUNCTION_AND_LINE_NO_PART "%s:%!():%#"
#else
#  define FUNCTION_AND_LINE_NO_PART "%!:%#"
#endif

#define TIMESTAMP_PART "%H:%M:%S.%f"
#define FINAL_PART "[%@] [%^%l%$] [" FUNCTION_AND_LINE_NO_PART "] %v"
  if (with_date)
    {
      formatter->set_pattern ("[%Y-%m-%d " TIMESTAMP_PART "] " FINAL_PART);
    }
  else
    {
      formatter->set_pattern ("[" TIMESTAMP_PART "] " FINAL_PART);
    }

#undef FUNCTION_AND_LINE_NO_PART
#undef TIMESTAMP_PART
#undef FINAL_PART

  sink->set_formatter (std::move (formatter));
}

static std::filesystem::path
make_log_file_path (const std::filesystem::path &log_dir)
{
  const auto str_datetime = utils::datetime::get_for_filename ();
  utils::io::mkdir (log_dir);
  return log_dir / (std::u8string (u8"log_") + str_datetime.to_u8_string ());
}

void
detail::SpdlogApi::init (bool for_testing, const std::filesystem::path &log_dir)
{
  if (logger_.load (std::memory_order_acquire)) [[unlikely]]
    return;

  std::call_once (init_flag_, [this, for_testing, &log_dir] {
    auto impl = std::make_unique<Logger> ();
    impl->for_testing = for_testing;
    impl->log_file_path = make_log_file_path (log_dir);

    // 10 MB rotating file, 5 files max
    auto file_sink = std::make_shared<spdlog::sinks::rotating_file_sink_mt> (
      utils::Utf8String::from_path (impl->log_file_path).str (),
      1024 * 1024 * 10, 5);
    set_sink_pattern (file_sink, true);

    // stdout_color_sink_mt is the Windows console sink on Windows and the
    // ANSI sink on other platforms. The compiled spdlog library exports
    // only the sinks of its platform. In automatic color mode the Windows
    // sink colors the output only when stdout is a console.
    auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt> (
      spdlog::color_mode::automatic);
    set_sink_pattern (console_sink, false);

#ifdef _MSC_VER
    auto msvc_sink = std::make_shared<spdlog::sinks::msvc_sink_mt> ();
    set_sink_pattern (msvc_sink, false);
#endif

    // Ringbuffer for get_last_log_entries()
    auto ringbuffer_sink =
      std::make_shared<spdlog::sinks::ringbuffer_sink_mt> (1000);
    set_sink_pattern (ringbuffer_sink, false);

    auto error_handling_sink =
      std::make_shared<ErrorHandlingSink> (!for_testing);
    set_sink_pattern (error_handling_sink, false);

    impl->spd_logger = std::make_shared<spdlog::logger> (
      "zrythm",
      spdlog::sinks_init_list{
        file_sink, console_sink,
#ifdef _MSC_VER
        msvc_sink,
#endif
        ringbuffer_sink, error_handling_sink });

    impl->spd_logger->set_level (spdlog::level::debug);

    impl->spd_logger->set_error_handler ([for_testing] (const std::string &msg) {
      std::cerr << "Critical log: " << msg << std::endl;
      if (for_testing)
        abort ();
    });

    logger_.store (impl.release (), std::memory_order_release);
  });

  // Started after logger_ is set so early realtime messages are forwarded
  // rather than dropped
  init_rt_logging ();
}

void
detail::SpdlogApi::
  submit (std::source_location loc, LogLevel level, std::string msg) const
{
  auto * l = logger_.load (std::memory_order_acquire);
  if ((l == nullptr) || !l->spd_logger)
    return;

  spdlog::source_loc src{
    loc.file_name (), static_cast<int> (loc.line ()), loc.function_name ()
  };
  l->spd_logger->log (src, to_spdlog_level (level), msg);
}

namespace
{

/**
 * Forwards a message of Qt's own logging system to the application log,
 * with the logging category of the message.
 *
 * A critical message of Qt is logged as a warning: the application log
 * ends the process on an error-level message, and a critical message of
 * Qt does not end it.
 */
void
log_qt_message (
  QtMsgType                 type,
  const QMessageLogContext &context,
  const QString            &message)
{
  const auto category =
    context.category != nullptr
      ? std::string_view (context.category)
      : std::string_view ("qt");
  const auto text = Utf8String::from_qstring (message);
  switch (type)
    {
    case QtDebugMsg:
      z_debug ("[{}] {}", category, text);
      break;
    case QtInfoMsg:
      z_info ("[{}] {}", category, text);
      break;
    case QtWarningMsg:
    case QtCriticalMsg:
      z_warning ("[{}] {}", category, text);
      break;
    case QtFatalMsg:
      z_critical ("[{}] {}", category, text);
      break;
    }
}

} // namespace

void
init_logging (const UserDirectories &user_dirs)
{
  detail::log_api<>.init (false, user_dirs.cache_dir ());
  qInstallMessageHandler (log_qt_message);
}

void
init_test_logging ()
{
  detail::log_api<>.init (
    true, utils::io::get_temp_path () / "zrythm_test_logs");
}

bool
is_logging_initialized ()
{
  return detail::log_api<>.logger_.load (std::memory_order_acquire) != nullptr;
}

bool
should_log (LogLevel level) noexcept
{
  auto * l = detail::log_api<>.logger_.load (std::memory_order_acquire);
  return (l != nullptr) && l->spd_logger
         && l->spd_logger->should_log (to_spdlog_level (level));
}

std::vector<Utf8String>
get_last_log_entries (size_t count)
{
  auto * l = detail::log_api<>.logger_.load (std::memory_order_acquire);
  if ((l == nullptr) || !l->spd_logger)
    return {};

  auto &sinks = l->spd_logger->sinks ();
  auto  it = std::ranges::find_if (sinks, [] (const auto &sink) {
    return nullptr
           != dynamic_cast<spdlog::sinks::ringbuffer_sink_mt *> (sink.get ());
  });
  if (it == sinks.end ())
    return {};
  auto buffer_sink =
    std::dynamic_pointer_cast<spdlog::sinks::ringbuffer_sink_mt> (*it);
  if (!buffer_sink)
    return {};
  return buffer_sink->last_formatted (count)
         | std::views::transform ([&] (const auto &entry) {
             return Utf8String::from_utf8_encoded_string (entry);
           })
         | std::ranges::to<std::vector> ();
}

std::filesystem::path
get_log_file_path ()
{
  auto * l = detail::log_api<>.logger_.load (std::memory_order_acquire);
  if (l == nullptr)
    return {};
  return l->log_file_path;
}

} // namespace zrythm::utils
