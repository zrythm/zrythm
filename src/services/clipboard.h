// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <utility>

#include "structure/project/clipboard_payload.h"

#include <QByteArray>
#include <QObject>
#include <QString>

namespace zrythm::services
{

/**
 * @brief Application-wide clipboard for project objects (arranger objects,
 * tracks and plugins).
 *
 * Holds the in-process payload. A clipboard with a text source also
 * publishes each payload there as compressed text and adopts a valid
 * payload that appears there, which is what makes a paste work across
 * projects and Zrythm instances. A single instance is shared by all
 * project sessions.
 *
 * Text that is not a valid payload leaves the in-process payload intact.
 */
class Clipboard : public QObject
{
  Q_OBJECT

public:
  /**
   * @brief The source of the text a clipboard exchanges with other
   * Zrythm instances.
   *
   * read_text() returns the text that is there now, or an empty string
   * when there is none. write_text() stores a text there. Both
   * functions are set, or neither is.
   *
   * Both functions run on the thread of the clipboard. read_text() may
   * run a nested event loop before it returns.
   */
  struct TextSource
  {
    std::function<QString ()>             read_text;
    std::function<void (const QString &)> write_text;
  };

  /**
   * @brief A payload already encoded as clipboard text and verified against
   * ClipboardPayload::kMaxClipboardTextLength.
   *
   * Constructed by prepare_payload() and published with set_prepared_payload()
   * so validation and publication share one encoding pass.
   */
  class PreparedPayload
  {
  public:
    PreparedPayload (PreparedPayload &&) noexcept = default;
    PreparedPayload &operator= (PreparedPayload &&) noexcept = default;
    PreparedPayload (const PreparedPayload &) = delete;
    PreparedPayload &operator= (const PreparedPayload &) = delete;

  private:
    friend class Clipboard;

    PreparedPayload (
      structure::project::ClipboardPayload payload,
      QString                              encoded_text)
        : payload_ (std::move (payload)), encoded_text_ (std::move (encoded_text))
    {
    }

    structure::project::ClipboardPayload payload_;
    QString                              encoded_text_;
  };

  /**
   * @brief Creates a clipboard.
   *
   * @param text_source The source of the text the clipboard exchanges
   * with other Zrythm instances. A default-constructed source keeps
   * every payload in this process.
   * @param parent The parent object.
   */
  explicit Clipboard (TextSource text_source = {}, QObject * parent = nullptr);

  /**
   * @brief Encodes @p payload and checks its length against
   * ClipboardPayload::kMaxClipboardTextLength.
   *
   * @return The prepared payload, or the encoded character count when it
   * exceeds ClipboardPayload::kMaxClipboardTextLength.
   */
  [[nodiscard]] static std::expected<PreparedPayload, qsizetype>
  prepare_payload (structure::project::ClipboardPayload payload);

  /**
   * @brief Publishes a payload prepared by prepare_payload() in this process
   * and, with a text source, writes its encoded text there.
   *
   * If writing to the text source throws, the clipboard keeps its previous
   * payload and does not emit payloadChanged().
   */
  void set_prepared_payload (PreparedPayload prepared);

  /**
   * @brief Stores a payload in this process and, with a text source, as
   * text there.
   *
   * The payload is taken by value: pass a temporary or std::move an
   * lvalue to avoid copying the registry JSON.
   *
   * @throw utils::ZrythmException if the encoded text exceeds
   * ClipboardPayload::kMaxClipboardTextLength (it could never be decoded
   * by another instance); the clipboard keeps its previous payload.
   */
  void set_payload (structure::project::ClipboardPayload payload);

  /**
   * @brief Returns the current payload, if any.
   *
   * It may have been adopted from the text source (written by another
   * Zrythm instance).
   */
  const std::optional<structure::project::ClipboardPayload> &payload () const
  {
    return payload_;
  }

  bool has_arranger_objects () const;
  bool has_tracks () const;
  bool has_plugins () const;

  /**
   * @brief Reads the text source and adopts its text as the payload
   * when it is a valid Zrythm payload.
   *
   * Does nothing without a text source. The owner of the text source
   * calls this when the text there changed.
   */
  void reload_from_text_source ();

Q_SIGNALS:
  void payloadChanged ();

private:
  std::optional<structure::project::ClipboardPayload> payload_;

  /** Length and hash of the text last seen (written by us or adopted),
   * to avoid reacting to the same contents twice without pinning the
   * text in memory. */
  qsizetype  last_seen_text_length_{ -1 };
  QByteArray last_seen_text_hash_;

  /** True while reload_from_text_source() is running: reading the text
   * can run a nested event loop, which must not re-enter the reload. */
  bool reloading_{ false };

  /** Bumped by every set_payload(). A reload whose text read spanned a
   * set_payload (nested event loop) detects the change and discards its
   * stale text. */
  std::uint64_t payload_generation_{ 0 };

  /** Returns whether @p text is the text last remembered. */
  [[nodiscard]] bool text_is_known (const QString &text) const;

  /** Remembers @p text as the text last seen. */
  void remember_text (const QString &text);

  TextSource text_source_;
};

} // namespace zrythm::services
