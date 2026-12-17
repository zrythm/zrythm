// SPDX-FileCopyrightText: © 2024 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense
/*
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 * Copyright 2011-2022 David Robillard <d@drobilla.net>
 * SPDX-License-Identifier: ISC
 */

#pragma once

#include <atomic>
#include <cstddef>
#include <memory>

/**
 * @brief A fixed-size ring buffer of elements of type `T`.
 *
 * Safe for one producer thread and one consumer thread at the same time.
 * The writer owns write_head_ and the reader owns read_head_; each side
 * reads the other's head with acquire and stores its own with release. The
 * writer never overwrites unread elements: a write that does not fit
 * fails and leaves the buffer as it was.
 *
 * The buffer holds one more slot than the capacity given to the
 * constructor, which tells a full buffer from an empty one.
 *
 * The `write` and `read` functions return `true` if the operation was
 * successful, and `false` otherwise (e.g., if the buffer is full or empty,
 * respectively).
 *
 * The `capacity`, `write_space`, and `read_space` functions can be used to
 * query the current state of the buffer.
 */
template <typename T> class RingBuffer
{
public:
  explicit RingBuffer (size_t size)
      : size_ (size + 1), buf_ (std::make_unique<T[]> (size_)), read_head_ (0),
        write_head_ (0)
  {
  }

  RingBuffer (const RingBuffer &other)
      : size_ (other.size_), buf_ (std::make_unique<T[]> (other.size_)),
        read_head_ (other.read_head_.load ()),
        write_head_ (other.write_head_.load ())
  {
    std::copy (other.buf_.get (), other.buf_.get () + size_, buf_.get ());
  }

#if 0
  RingBuffer (RingBuffer &&other) noexcept
      : size_ (other.size_), buf_ (std::move (other.buf_)),
        read_head_ (other.read_head_.load ()),
        write_head_ (other.write_head_.load ())
  {
    other.size_ = 0;
    other.read_head_.store (0);
    other.write_head_.store (0);
  }
#endif

#if 0
  RingBuffer &operator= (const RingBuffer &other)
  {
    if (this != &other)
      {
        size_ = other.size_;
        buf_ = std::make_unique<T[]> (other.size_);
        std::copy (other.buf_.get (), other.buf_.get () + size_, buf_.get ());
        read_head_.store (other.read_head_.load ());
        write_head_.store (other.write_head_.load ());
      }
    return *this;
  }

  RingBuffer &operator= (RingBuffer &&other) noexcept
  {
    if (this != &other)
      {
        size_ = other.size_;
        buf_ = std::move (other.buf_);
        read_head_.store (other.read_head_.load ());
        write_head_.store (other.write_head_.load ());
        other.size_ = 0;
        other.read_head_.store (0);
        other.write_head_.store (0);
      }
    return *this;
  }
#endif

  bool write (const T &src)
  {
    const size_t write_pos = write_head_.load (std::memory_order_relaxed);
    const size_t next_pos = increment_pos (write_pos);
    if (next_pos == read_head_.load (std::memory_order_acquire))
      {
        return false;
      }
    buf_[write_pos] = src;
    write_head_.store (next_pos, std::memory_order_release);
    return true;
  }

  bool write_multiple (const T * src, size_t count)
  {
    const size_t write_pos = write_head_.load (std::memory_order_relaxed);
    const size_t read_pos = read_head_.load (std::memory_order_acquire);
    const size_t available_space = (read_pos - write_pos - 1 + size_) % size_;

    if (count > available_space)
      {
        return false;
      }

    for (size_t i = 0; i < count; ++i)
      {
        buf_[(write_pos + i) % size_] = src[i];
      }

    write_head_.store ((write_pos + count) % size_, std::memory_order_release);
    return true;
  }

  /**
   * @brief Advances the read head past @p num_elements elements.
   *
   * Reader-side only: the consumer calls it, never the producer.
   *
   * @return true if the elements were skipped, false if fewer than
   * @p num_elements elements are available to read.
   */
  bool skip (size_t num_elements)
  {
    const size_t read_pos = read_head_.load (std::memory_order_relaxed);
    const size_t write_pos = write_head_.load (std::memory_order_acquire);
    const size_t available_elements = (write_pos - read_pos) % size_;

    if (num_elements > available_elements)
      {
        return false;
      }

    read_head_.store (
      (read_pos + num_elements) % size_, std::memory_order_release);
    return true;
  }

  bool read (T &dst)
  {
    const size_t read_pos = read_head_.load (std::memory_order_relaxed);
    if (read_pos == write_head_.load (std::memory_order_acquire))
      {
        return false;
      }
    dst = buf_[read_pos];
    read_head_.store (increment_pos (read_pos), std::memory_order_release);
    return true;
  }

  /**
   * @brief Peek a single element from the ring buffer without moving the read
   * head.
   *
   * This function attempts to peek the next element from the current read
   * position without modifying the state of the buffer.
   *
   * @param[out] dst Reference to the variable where the peeked element will be
   * stored.
   * @return true if an element was successfully peeked, false if the buffer is
   * empty.
   */
  bool peek (T &dst) const
  {
    const size_t read_pos = read_head_.load (std::memory_order_acquire);
    const size_t write_pos = write_head_.load (std::memory_order_acquire);

    if (read_pos == write_pos)
      {
        return false; // Buffer is empty
      }

    dst = buf_[read_pos];
    return true;
  }

  /**
   * @brief Sets both heads back to the start, which empties the buffer.
   *
   * Not thread-safe: call it only when there is no reader and no writer.
   */
  void reset ()
  {
    read_head_.store (0, std::memory_order_relaxed);
    write_head_.store (0, std::memory_order_relaxed);
  }

  size_t capacity () const { return size_ - 1; }

  size_t write_space () const
  {
    size_t read_pos = read_head_.load (std::memory_order_relaxed);
    size_t write_pos = write_head_.load (std::memory_order_relaxed);
    if (write_pos >= read_pos)
      {
        return (size_ - write_pos) + read_pos - 1;
      }
    else
      {
        return read_pos - write_pos - 1;
      }
  }

  size_t read_space () const
  {
    size_t read_pos = read_head_.load (std::memory_order_relaxed);
    size_t write_pos = write_head_.load (std::memory_order_relaxed);
    if (write_pos >= read_pos)
      {
        return write_pos - read_pos;
      }
    else
      {
        return (size_ - read_pos) + write_pos;
      }
  }

  bool can_read_multiple (size_t count) const { return count <= read_space (); }

  bool read_multiple (T * dst, size_t count)
  {
    const size_t read_pos = read_head_.load (std::memory_order_relaxed);
    const size_t write_pos = write_head_.load (std::memory_order_acquire);
    const size_t available = (write_pos - read_pos + size_) % size_;

    if (count > available)
      {
        return false;
      }

    for (size_t i = 0; i < count; ++i)
      {
        dst[i] = buf_[(read_pos + i) % size_];
      }

    read_head_.store ((read_pos + count) % size_, std::memory_order_release);
    return true;
  }

private:
  size_t increment_pos (size_t pos) const { return (pos + 1) % size_; }

  const size_t         size_;
  std::unique_ptr<T[]> buf_;
  std::atomic<size_t>  read_head_;
  std::atomic<size_t>  write_head_;
};
