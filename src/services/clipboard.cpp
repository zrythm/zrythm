// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <utility>

#include "utils/format_qt.h"

#include "services/clipboard.h"
#include "utils/exceptions.h"

#include <QCryptographicHash>

namespace zrythm::services
{

namespace
{
struct ReentrancyGuard
{
  bool &flag_;
  explicit ReentrancyGuard (bool &flag) : flag_ (flag) { flag_ = true; }
  ~ReentrancyGuard () { flag_ = false; }
};
} // namespace

Clipboard::Clipboard (TextSource text_source, QObject * parent)
    : QObject (parent), text_source_ (std::move (text_source))
{
  assert (
    static_cast<bool> (text_source_.read_text)
      == static_cast<bool> (text_source_.write_text)
    && "A TextSource has both functions or neither");
}

bool
Clipboard::has_arranger_objects () const
{
  return payload_.has_value ()
         && payload_->type ()
              == structure::project::ClipboardPayload::Type::ArrangerObjects;
}

bool
Clipboard::has_tracks () const
{
  return payload_.has_value ()
         && payload_->type () == structure::project::ClipboardPayload::Type::Tracks;
}

bool
Clipboard::has_plugins () const
{
  return payload_.has_value ()
         && payload_->type () == structure::project::ClipboardPayload::Type::Plugins;
}

std::expected<Clipboard::PreparedPayload, qsizetype>
Clipboard::prepare_payload (structure::project::ClipboardPayload payload)
{
  auto text = payload.encode_to_clipboard_text ();
  // Refuse at the source: the decoder rejects texts this large, so a
  // payload that encodes past the cap could never be adopted by another
  // instance (including this one after a restart)
  if (
    text.size () > structure::project::ClipboardPayload::kMaxClipboardTextLength)
    {
      return std::unexpected (text.size ());
    }
  return PreparedPayload (std::move (payload), std::move (text));
}

void
Clipboard::set_prepared_payload (PreparedPayload prepared)
{
  auto       previous_payload = std::move (payload_);
  const auto previous_length = last_seen_text_length_;
  auto       previous_hash = last_seen_text_hash_;

  payload_ = std::move (prepared.payload_);
  ++payload_generation_;
  remember_text (prepared.encoded_text_);
  if (text_source_.write_text)
    {
      try
        {
          text_source_.write_text (prepared.encoded_text_);
        }
      catch (...)
        {
          payload_ = std::move (previous_payload);
          last_seen_text_length_ = previous_length;
          last_seen_text_hash_ = std::move (previous_hash);
          throw;
        }
    }

  Q_EMIT payloadChanged ();
}

void
Clipboard::set_payload (structure::project::ClipboardPayload payload)
{
  // Encode first: if it throws, the clipboard keeps its previous payload
  // and listeners are not told about a payload that never landed
  auto prepared = prepare_payload (std::move (payload));
  if (!prepared.has_value ())
    {
      throw utils::ZrythmException (
        fmt::format (
          "Clipboard payload of {} characters exceeds the maximum of {} "
          "and cannot be copied",
          prepared.error (),
          structure::project::ClipboardPayload::kMaxClipboardTextLength));
    }
  set_prepared_payload (std::move (*prepared));
}

bool
Clipboard::text_is_known (const QString &text) const
{
  return text.size () == last_seen_text_length_
         && QCryptographicHash::hash (text.toUtf8 (), QCryptographicHash::Sha256)
              == last_seen_text_hash_;
}

void
Clipboard::remember_text (const QString &text)
{
  last_seen_text_length_ = text.size ();
  last_seen_text_hash_ =
    QCryptographicHash::hash (text.toUtf8 (), QCryptographicHash::Sha256);
}

void
Clipboard::reload_from_text_source ()
{
  if (!text_source_.read_text)
    return;

  // A text source may run a nested event loop before it returns (a
  // window system transfers the text from the clipboard owner), which
  // re-enters this function: ignore nested calls so a stale read cannot
  // overwrite a newer payload
  if (reloading_)
    return;
  ReentrancyGuard reentrancy_guard{ reloading_ };

  const auto generation_before_read = payload_generation_;
  const auto text = text_source_.read_text ();
  // The read can run a nested event loop, during which a new payload may
  // have been stored: the text read is stale then and must not overwrite
  // the newer payload
  if (payload_generation_ != generation_before_read)
    return;
  if (text_is_known (text))
    return;

  auto decoded =
    structure::project::ClipboardPayload::decode_from_clipboard_text (text);
  if (!decoded.has_value ())
    {
      // Decoding is deterministic: remember prefixed texts that failed
      // so the decompress+parse+validate cost is paid once per distinct
      // text. Oversized texts are rejected on size alone and skip the
      // hashing (a hash of them would cost a full pass over the text).
      if (
        text.size ()
          <= structure::project::ClipboardPayload::kMaxClipboardTextLength
        && text.startsWith (
          QString::fromUtf8 (
            structure::project::ClipboardPayload::kTextPrefix.data (),
            structure::project::ClipboardPayload::kTextPrefix.size ())))
        {
          remember_text (text);
        }
      return;
    }

  remember_text (text);
  payload_ = std::move (decoded);
  Q_EMIT payloadChanged ();
}

} // namespace zrythm::services
