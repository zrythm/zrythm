// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <new>
#include <vector>

namespace zrythm::utils
{

/**
 * @brief The object one thread holds in a @ref HazardSlot.
 *
 * Only the thread that owns this object writes it. The object fills whole
 * cache lines, so that the control thread can read it without sharing a
 * line with the data this thread works on.
 */
template <typename T>
class alignas (std::hardware_destructive_interference_size) HazardPointer
{
public:
  /** @brief The object this thread holds, or null. */
  const T * get () const noexcept [[clang::nonblocking]]
  {
    return object_.load (std::memory_order_acquire);
  }

  /** @brief Holds @p object from now on. */
  void set (const T * object) noexcept [[clang::nonblocking]]
  {
    object_.store (object, std::memory_order_release);
  }

  /** @brief Holds no object from now on. */
  void clear () noexcept [[clang::nonblocking]] { set (nullptr); }

private:
  std::atomic<const T *> object_{ nullptr };
};

/**
 * @brief A slot for one object that any number of threads read while a
 * control thread replaces and frees it.
 *
 * Every reading thread registers a HazardPointer. It gets the object only
 * through acquire(), which stores the object in the hazard pointer of the
 * thread first, and it touches the result only until its next acquire()
 * or HazardPointer::clear(). The control thread replaces the object with
 * exchange() and frees the replaced object only after
 * any_hazard_pointer_matches() returned false for it.
 *
 * Two fences make this safe on every architecture:
 *
 * - acquire() stores the object, then passes a seq_cst fence, then reads
 *   the slot again. When the object was replaced in between, it takes the
 *   object installed since.
 * - any_hazard_pointer_matches() passes a seq_cst fence, then reads
 *   every hazard pointer. A thread that stored an object which left the
 *   slot before the call is seen by these reads, unless it noticed the
 *   replacement and holds another object instead.
 *
 * So either the control thread sees that a thread holds the object, or
 * that thread notices the replacement before it touches the object.
 */
template <typename T> class HazardSlot
{
public:
  /**
   * @brief Registers @p hazard_pointer, which must outlive the
   * registration.
   *
   * Only the control thread calls this, and never while
   * @ref any_hazard_pointer_matches() runs. May allocate.
   */
  void
  register_hazard_pointer (HazardPointer<T> &hazard_pointer) [[clang::blocking]]
  {
    hazard_pointers_.push_back (&hazard_pointer);
  }

  /**
   * @brief Unregisters @p hazard_pointer.
   *
   * Same conditions as @ref register_hazard_pointer(). The thread that
   * owns @p hazard_pointer ended, or holds no object.
   */
  void unregister_hazard_pointer (HazardPointer<T> &hazard_pointer)
    [[clang::blocking]]
  {
    std::erase (hazard_pointers_, &hazard_pointer);
  }

  /**
   * @brief The object in the slot, or null.
   *
   * The caller makes sure that the object is not freed while it uses it.
   */
  T * load () const noexcept [[clang::nonblocking]]
  {
    return object_.load (std::memory_order_acquire);
  }

  /**
   * @brief Puts @p object in the slot and returns the object it replaces.
   */
  T * exchange (T * object) noexcept [[clang::nonblocking]]
  {
    return object_.exchange (object);
  }

  /**
   * @brief The object in the slot, held by @p hazard_pointer, or null
   * when the slot is empty.
   *
   * The result may be touched until the thread that owns @p
   * hazard_pointer calls this function or @ref HazardPointer::clear()
   * again.
   *
   * A thread whose hazard pointer already holds the object in the slot
   * gets it again without a fence. The scan that frees the object still
   * sees that hazard pointer: the scan comes after the object left the
   * slot, which is after the thread first held it.
   *
   * Each load of the slot is an acquire load, so the object is
   * constructed before the caller touches it.
   */
  T * acquire (HazardPointer<T> &hazard_pointer) noexcept [[clang::nonblocking]]
  {
    for (;;)
      {
        T * object = object_.load (std::memory_order_acquire);
        if (object == hazard_pointer.get ())
          {
            return object;
          }

        hazard_pointer.set (object);
        std::atomic_thread_fence (std::memory_order_seq_cst);
        if (object_.load (std::memory_order_acquire) == object)
          {
            return object;
          }
      }
  }

  /**
   * @brief Whether a registered hazard pointer holds an object that @p
   * match accepts. A hazard pointer that holds no object does not count.
   *
   * The control thread calls this for an object only after the object left
   * the slot, and it frees the object only when this function returns
   * false for it.
   *
   * @param match A callable that takes `const T *` and returns whether
   * the object is one of those to be freed. It is asked only about
   * objects that a hazard pointer holds.
   */
  template <typename Match>
  bool any_hazard_pointer_matches (const Match &match) const [[clang::blocking]]
  {
    std::atomic_thread_fence (std::memory_order_seq_cst);
    return std::ranges::any_of (
      hazard_pointers_, [&match] (const HazardPointer<T> * hazard_pointer) {
        const T * object = hazard_pointer->get ();
        return object != nullptr && match (object);
      });
  }

private:
  std::atomic<T *> object_{ nullptr };

  /** The registered hazard pointers. Control thread only. */
  std::vector<HazardPointer<T> *> hazard_pointers_;
};

} // namespace zrythm::utils
