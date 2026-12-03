// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstddef>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "services/clipboard.h"
#include "structure/project/clipboard_payload.h"
#include "utils/exceptions.h"
#include "utils/serialization.h"

#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QStringList>

#include "helpers/scoped_qcoreapplication.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::services
{

class ClipboardTest
    : public ::testing::Test,
      public test_helpers::ScopedQCoreApplication
{
protected:
  // A fake text source: reading returns whatever was last written to
  // it, unless the test overrides the text to simulate an external
  // write.
  QString     written_text_;
  int         write_count_{ 0 };
  QStringList written_texts_;

  /** A clipboard over the fake text source. */
  std::unique_ptr<Clipboard> make_clipboard ()
  {
    return std::make_unique<Clipboard> (Clipboard::TextSource{
      .read_text = [this] () { return written_text_; },
      .write_text =
        [this] (const QString &text) {
          written_text_ = text;
          ++write_count_;
          written_texts_.append (text);
        } });
  }

  static structure::project::ClipboardPayload
  make_payload (structure::project::ClipboardPayload::Type type)
  {
    nlohmann::json j;
    j[utils::serialization::kDocumentTypeKey] =
      structure::project::ClipboardPayload::kDocumentType;
    j["formatVersion"] = structure::project::ClipboardPayload::kFormatVersion;
    j["payloadType"] = [payload_type = type] {
      switch (payload_type)
        {
        case structure::project::ClipboardPayload::Type::ArrangerObjects:
          return std::string{ "arrangerObjects" };
        case structure::project::ClipboardPayload::Type::Tracks:
          return std::string{ "tracks" };
        case structure::project::ClipboardPayload::Type::Plugins:
          return std::string{ "plugins" };
        }
      throw std::invalid_argument{ "unreachable" };
    }();
    j["sourceProjectId"] = "project-a";
    j["metadata"] = nlohmann::json::object ();
    nlohmann::json registry = nlohmann::json::object ();
    registry[structure::project::ProjectRegistry::kPortsKey] =
      nlohmann::json::array ();
    registry[structure::project::ProjectRegistry::kParametersKey] =
      nlohmann::json::array ();
    registry[structure::project::ProjectRegistry::kPluginsKey] =
      nlohmann::json::array ();
    registry[structure::project::ProjectRegistry::kTracksKey] =
      nlohmann::json::array ();
    registry[structure::project::ProjectRegistry::kAutomationTracksKey] =
      nlohmann::json::array ();
    registry[structure::project::ProjectRegistry::kLanesKey] =
      nlohmann::json::array ();
    registry[structure::project::ProjectRegistry::kClipSlotsKey] =
      nlohmann::json::array ();
    registry[structure::project::ProjectRegistry::kArrangerObjectsKey] =
      nlohmann::json::array ();
    registry[structure::project::ProjectRegistry::kFileAudioSourcesKey] =
      nlohmann::json::array ();
    registry[structure::project::ProjectRegistry::kChannelSendsKey] =
      nlohmann::json::array ();
    j["registry"] = std::move (registry);
    j["roots"] = nlohmann::json::array ();
    return j.get<structure::project::ClipboardPayload> ();
  }
};

TEST_F (ClipboardTest, SetPayloadStoresThePayloadAndWritesItsText)
{
  auto clipboard = make_clipboard ();
  EXPECT_FALSE (clipboard->payload ().has_value ());
  EXPECT_FALSE (clipboard->has_arranger_objects ());
  EXPECT_FALSE (clipboard->has_tracks ());
  EXPECT_FALSE (clipboard->has_plugins ());

  int                     changes = 0;
  QMetaObject::Connection conn = QObject::connect (
    clipboard.get (), &Clipboard::payloadChanged, clipboard.get (),
    [&changes] () { ++changes; });

  clipboard->set_payload (
    make_payload (structure::project::ClipboardPayload::Type::ArrangerObjects));
  EXPECT_EQ (changes, 1);
  EXPECT_TRUE (clipboard->has_arranger_objects ());
  EXPECT_FALSE (clipboard->has_tracks ());
  EXPECT_FALSE (clipboard->has_plugins ());
  ASSERT_TRUE (clipboard->payload ().has_value ());
  EXPECT_EQ (
    clipboard->payload ()->type (),
    structure::project::ClipboardPayload::Type::ArrangerObjects);
  EXPECT_EQ (write_count_, 1);
  EXPECT_TRUE (written_text_.startsWith (
    structure::project::ClipboardPayload::kTextPrefix.data ()));

  QObject::disconnect (conn);
}

// A clipboard without a text source stores its payloads and tells its
// listeners; a reload has nothing to read and changes nothing
TEST_F (ClipboardTest, AClipboardWithoutTextSourceKeepsItsPayloadInTheProcess)
{
  // Declared before the clipboard so that it outlives the connection
  int       changes = 0;
  Clipboard clipboard;
  EXPECT_FALSE (clipboard.payload ().has_value ());

  QObject::connect (
    &clipboard, &Clipboard::payloadChanged, &clipboard,
    [&changes] () { ++changes; });

  clipboard.set_payload (
    make_payload (structure::project::ClipboardPayload::Type::Tracks));
  EXPECT_EQ (changes, 1);
  EXPECT_TRUE (clipboard.has_tracks ());

  clipboard.reload_from_text_source ();
  EXPECT_EQ (changes, 1);
  ASSERT_TRUE (clipboard.payload ().has_value ());
  EXPECT_EQ (
    clipboard.payload ()->type (),
    structure::project::ClipboardPayload::Type::Tracks);
}

TEST_F (ClipboardTest, SetPayloadRefusesTextBeyondDecodeCap)
{
  auto clipboard = make_clipboard ();
  clipboard->set_payload (
    make_payload (structure::project::ClipboardPayload::Type::ArrangerObjects));
  ASSERT_TRUE (clipboard->payload ().has_value ());
  EXPECT_EQ (write_count_, 1);

  // Incompressible filler with a fixed seed: the compressed and encoded
  // text stays past the decode cap, so the copy could never be adopted
  // by another instance
  std::mt19937                       rng{ 42 };
  std::uniform_int_distribution<int> pick{ 0, 63 };
  constexpr std::string_view         alphabet{
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
  };
  std::string filler (20LL * 1024 * 1024, ' ');
  for (char &c : filler)
    c = alphabet[static_cast<std::size_t> (pick (rng))];

  nlohmann::json j =
    make_payload (structure::project::ClipboardPayload::Type::ArrangerObjects);
  j["metadata"]["filler"] = filler;

  EXPECT_THROW (
    clipboard->set_payload (j.get<structure::project::ClipboardPayload> ()),
    utils::ZrythmException);

  // The previous payload and the text source are untouched
  ASSERT_TRUE (clipboard->payload ().has_value ());
  EXPECT_EQ (write_count_, 1);
}

TEST_F (ClipboardTest, ReloadIgnoresOwnWrites)
{
  auto clipboard = make_clipboard ();
  clipboard->set_payload (
    make_payload (structure::project::ClipboardPayload::Type::Tracks));
  EXPECT_TRUE (clipboard->has_tracks ());

  // A reload after our own write must not emit or replace anything
  int  changes = 0;
  auto conn = QObject::connect (
    clipboard.get (), &Clipboard::payloadChanged, clipboard.get (),
    [&changes] () { ++changes; });
  clipboard->reload_from_text_source ();
  EXPECT_EQ (changes, 0);
  EXPECT_TRUE (clipboard->has_tracks ());
  QObject::disconnect (conn);
}

TEST_F (ClipboardTest, ReloadAdoptsValidExternalPayload)
{
  auto clipboard = make_clipboard ();
  clipboard->set_payload (
    make_payload (structure::project::ClipboardPayload::Type::Tracks));

  // Simulate another Zrythm instance writing a plugins payload
  const auto external =
    make_payload (structure::project::ClipboardPayload::Type::Plugins);
  written_text_ = external.encode_to_clipboard_text ();

  clipboard->reload_from_text_source ();
  EXPECT_TRUE (clipboard->has_plugins ());
  EXPECT_FALSE (clipboard->has_tracks ());
  ASSERT_TRUE (clipboard->payload ().has_value ());
  EXPECT_EQ (
    clipboard->payload ()->type (),
    structure::project::ClipboardPayload::Type::Plugins);
}

TEST_F (ClipboardTest, ReloadKeepsPayloadOnUnrelatedText)
{
  auto clipboard = make_clipboard ();
  clipboard->set_payload (
    make_payload (structure::project::ClipboardPayload::Type::Tracks));
  EXPECT_TRUE (clipboard->has_tracks ());

  written_text_ = QStringLiteral ("just some text");
  clipboard->reload_from_text_source ();
  EXPECT_TRUE (clipboard->has_tracks ());
}

TEST_F (ClipboardTest, PayloadStoredDuringTextReadWinsOverReadText)
{
  // Reading the text can run a nested event loop in which a new payload
  // is stored: the text read is stale then and must not overwrite it
  Clipboard * clipboard_ptr = nullptr;
  bool        stored_during_read = false;
  auto        clipboard = std::make_unique<Clipboard> (Clipboard::TextSource{
    .read_text =
      [this, &clipboard_ptr, &stored_during_read] () {
        if (clipboard_ptr != nullptr && !stored_during_read)
          {
            stored_during_read = true;
            clipboard_ptr->set_payload (make_payload (
              structure::project::ClipboardPayload::Type::Tracks));
          }
        return written_text_;
      },
    .write_text = [] (const QString &) { } });
  clipboard_ptr = clipboard.get ();

  written_text_ =
    make_payload (structure::project::ClipboardPayload::Type::Plugins)
      .encode_to_clipboard_text ();
  clipboard->reload_from_text_source ();

  ASSERT_TRUE (clipboard->payload ().has_value ());
  EXPECT_EQ (
    clipboard->payload ()->type (),
    structure::project::ClipboardPayload::Type::Tracks);
  EXPECT_FALSE (clipboard->has_plugins ());
}

TEST_F (ClipboardTest, NestedReloadDuringTextReadIsDropped)
{
  // A reload re-entered from inside the text read returns at once; the
  // outer reload proceeds unaffected
  Clipboard * clipboard_ptr = nullptr;
  bool        reentered = false;
  auto        clipboard = std::make_unique<Clipboard> (Clipboard::TextSource{
    .read_text =
      [this, &clipboard_ptr, &reentered] () {
        if (clipboard_ptr != nullptr && !reentered)
          {
            reentered = true;
            clipboard_ptr->reload_from_text_source ();
          }
        return written_text_;
      },
    .write_text = [] (const QString &) { } });
  clipboard_ptr = clipboard.get ();

  written_text_ =
    make_payload (structure::project::ClipboardPayload::Type::Plugins)
      .encode_to_clipboard_text ();
  clipboard->reload_from_text_source ();

  ASSERT_TRUE (clipboard->payload ().has_value ());
  EXPECT_EQ (
    clipboard->payload ()->type (),
    structure::project::ClipboardPayload::Type::Plugins);
}

} // namespace zrythm::services
