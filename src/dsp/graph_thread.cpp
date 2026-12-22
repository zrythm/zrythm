// SPDX-FileCopyrightText: © 2019-2022, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense
/*
 * This file incorporates work covered by the following copyright and
 * permission notices:
 *
 * ---
 *
 * Copyright (C) 2017, 2019 Robin Gareus <robin@gareus.org>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * ---
 *
 * Copyright (C) 2017, 2019 Robin Gareus <robin@gareus.org>
 * Copyright (C) 2002-2015 Paul Davis <paul@linuxaudiosystems.com>
 * Copyright (C) 2007-2009 David Robillard <d@drobilla.net>
 * Copyright (C) 2015-2018 Robin Gareus <robin@gareus.org>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * ---
 *
 * Copyright (C) 2001 Paul Davis
 * Copyright (C) 2004-2008 Grame
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2.1 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA 02111-1307, USA.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * ---
 */

#include <utility>

#include "utils/dsp_context.h"
#include "utils/logger.h"
#include "utils/threads.h"
#include "utils/tracy.h"

#include <fmt/format.h>

#ifndef _WIN32
#  include <sys/resource.h>
#endif

#include "dsp/graph_scheduler.h"
#include "dsp/graph_thread.h"
#include "utils/rt_thread_id.h"

#if defined(__has_feature) && __has_feature(realtime_sanitizer)
#  include <sanitizer/rtsan_interface.h>
#endif

namespace zrythm::dsp::graph
{

constexpr bool DEBUG_THREADS = false;

#ifdef __APPLE__
constexpr auto THREAD_STACK_SIZE = 0x80000; // 512kB
#else
constexpr auto THREAD_STACK_SIZE = 0x20000; // 128kB
#endif

void
GraphThread::on_reached_terminal_node () noexcept
{
  /* The installed generation does not change while a thread processes a
   * node of it: the next one is installed between cycles, while no graph
   * thread runs (see GraphScheduler::install_pending_generation()) */
  if (scheduler_.count_terminal_node (*this))
    {
      /* all terminal nodes have completed, we're done with this cycle. */

      /* Notify caller */
      scheduler_.callback_done_sem_.signal ();

      /* Ensure that all background threads are idle.
       * When freewheeling there may be an immediate restart:
       * If there are more threads than CPU cores, some worker- threads may only
       * be "on the way" to become idle.
       * A thread that exits on the way lowers the count again, so the wait
       * also ends when this thread is asked to exit. */
      while (
        scheduler_.idle_thread_cnt_.load ()
          != static_cast<int> (scheduler_.num_threads ())
        && !threadShouldExit ())
        {
#if defined(__has_feature) && __has_feature(realtime_sanitizer)
          __rtsan::ScopedDisabler d;
#endif
          yield ();
        }

      if (threadShouldExit ())
        return;

      /* wait for the next cycle to begin and start it */
      wait_for_next_cycle ();
      /* continue in worker-thread */
    }
}

bool
GraphThread::wait_for_next_cycle () noexcept
{
  for (;;)
    {
      /* This thread holds no generation while it waits */
      generation_hazard_pointer_.clear ();
      {
#if defined(__has_feature) && __has_feature(realtime_sanitizer)
        __rtsan::ScopedDisabler d;
#endif
        scheduler_.callback_start_sem_.wait ();
      }

      /* The request to exit can arrive together with the callback */
      if (threadShouldExit ())
        return false;

      if (scheduler_.start_cycle (*this))
        {
          return true;
        }

      /* The graph has no trigger node: the cycle is complete */
      scheduler_.callback_done_sem_.signal ();
    }
}

void
GraphThread::run_worker () noexcept
{
  /* The node to run next when the node processed before it handed it
   * over directly, instead of a node from the trigger queue */
  GraphNode * to_run_direct = nullptr;

  for (;;)
    {
      if (threadShouldExit ()) [[unlikely]]
        {
          return;
        }

      /* The node to run next: the first ready node downstream of the
       * previous one when there was one, otherwise a node from the queue */
      GraphNode * to_run = std::exchange (to_run_direct, nullptr);
      if (to_run == nullptr)
        {
          /* Returns null only when this thread is asked to exit */
          to_run = scheduler_.pop_node_or_sleep (*this);
          if (to_run == nullptr)
            {
              return;
            }
        }

      /* this thread has now claimed the graph node for processing - process it */
      if constexpr (DEBUG_THREADS)
        {
          z_info ("[{}]: running node", id_);
        }

      to_run->process (
        scheduler_.get_time_nfo (),
        scheduler_.get_latency_preroll_frames_at_buffer_start (),
        scheduler_.get_transport_for_this_cycle (),
        scheduler_.get_tempo_map_for_this_cycle ());

      /* if there are no outgoing edges, this is a terminal node */
      if (to_run->feeds ().empty ())
        {
          /* notify parent graph */
          on_reached_terminal_node ();
        }
      else
        {
          /* notify downstream nodes that depend on this node: the first
           * one that becomes ready is run by this thread next, the others
           * go to the queue for idle threads */
          to_run_direct = scheduler_.trigger_feeds (*this, *to_run);
        }
    }
}

void
GraphThread::run ()
{
  /* pre-create the unique identifier of this thread */
  rt_thread_id_.store (current_thread_id.get ());

  // join a workgroup if any
  juce::WorkgroupToken workgroup_token;
  if (audio_workgroup_.has_value ())
    {
      audio_workgroup_->join (workgroup_token);
    }

  bool process_nodes = true;
  if (is_main_)
    {
      auto graph = &scheduler_;

      /* Wait until all worker threads are active. A thread that exits
       * lowers the count again, so the wait also ends when this thread is
       * asked to exit. */
      while (
        graph->idle_thread_cnt_.load ()
          != static_cast<int> (graph->num_threads ())
        && !threadShouldExit ())
        {
          yield ();
        }

      /* Start the first cycle; later cycles are started from
       * on_reached_terminal_node() */
      process_nodes = wait_for_next_cycle ();

      /* after setup, the main-thread just becomes a normal worker */
    }

  if (process_nodes)
    {
      DspContextRAII dsp_context_raii;

      zrythm::utils::set_thread_name (
        id_ == -1 ? "DSP main" : fmt::format ("DSP worker {}", id_), 1780889180);

      z_info (
        "Worker thread {} created (num threads {})", id_,
        scheduler_.num_threads ());

      /* wait for all threads to get created */
      if (id_ < static_cast<int> (scheduler_.num_threads ()) - 1)
        {
          yield ();
        }

      run_worker ();

      if (id_ == -1)
        {
          z_info ("terminating main thread");
        }
      else
        {
          z_info ("[{}]: terminating thread", id_);
        }
    }

  /* Mark that this thread has completely finished execution */
  thread_finished_.store (true, std::memory_order_release);
}

GraphThread::GraphThread (
  const int                           id,
  const bool                          is_main,
  GraphScheduler                     &scheduler,
  std::optional<juce::AudioWorkgroup> workgroup)
    : juce::Thread (
        is_main ? "GraphWorkerMain" : fmt::format ("GraphWorker{}", id),
        utils::rt_worker_stack_size (THREAD_STACK_SIZE)),
      id_ (id), is_main_ (is_main), scheduler_ (scheduler),
      audio_workgroup_ (std::move (workgroup))
{
}

GraphThread::~GraphThread ()
{
  /* Wait for the thread to completely finish before destruction */
  wait_until_finished ();
}

void
GraphThread::wait_until_finished ()
{
  if (!thread_started_)
    {
      return;
    }

  waitForThreadToExit (-1);
  /* waitForThreadToExit() only polls and orders nothing: the acquire
   * load makes everything this thread wrote visible to the caller */
  while (!thread_finished_.load (std::memory_order_acquire))
    {
      yield ();
    }
}

} // namespace zrythm::dsp::graph
