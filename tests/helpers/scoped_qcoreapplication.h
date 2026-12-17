// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <chrono>
#include <memory>

#include <QCoreApplication>
#include <QString>
#include <QTest>

namespace zrythm::test_helpers
{

/**
 * @brief Base class for objects that start a Qt application.
 *
 * The constructor starts the application. Qt keeps the application name,
 * the application version, the organization name and the organization
 * domain for the whole process. The values they had before the
 * application started return when this object is destroyed.
 *
 * @see https://forum.qt.io/post/804638
 */
template <typename App> class ScopedApplication
{
public:
  ScopedApplication (const ScopedApplication &) = delete;
  ScopedApplication &operator= (const ScopedApplication &) = delete;
  ScopedApplication (ScopedApplication &&) = delete;
  ScopedApplication &operator= (ScopedApplication &&) = delete;

  ~ScopedApplication ()
  {
    app_.reset ();
    QCoreApplication::setApplicationName (application_name_);
    QCoreApplication::setApplicationVersion (application_version_);
    QCoreApplication::setOrganizationName (organization_name_);
    QCoreApplication::setOrganizationDomain (organization_domain_);
  }

protected:
  /**
   * @brief Starts the application of type App with the arguments @p argv,
   * which are @p argc entries without the terminating null.
   *
   * The arguments must outlive this object.
   */
  ScopedApplication (int &argc, char ** argv)
  {
    // Central knob for the QTest::qWaitFor()/QTRY_* timeout. Matches Qt's
    // own 5s default; stored explicitly so there is one place to tune it
    // (individual calls can still pass their own timeout).
    QTest::defaultTryTimeout.store (
      std::chrono::seconds (5), std::memory_order_relaxed);
    application_name_ = QCoreApplication::applicationName ();
    application_version_ = QCoreApplication::applicationVersion ();
    organization_name_ = QCoreApplication::organizationName ();
    organization_domain_ = QCoreApplication::organizationDomain ();
    app_ = std::make_unique<App> (argc, argv);
  }

private:
  QString              application_name_;
  QString              application_version_;
  QString              organization_name_;
  QString              organization_domain_;
  std::unique_ptr<App> app_;
};

/**
 * @brief A base class that starts a QCoreApplication.
 *
 * This is needed in order to test signal functionality.
 */
class ScopedQCoreApplication : public ScopedApplication<QCoreApplication>
{
public:
  /**
   * @brief Starts the application without arguments.
   */
  ScopedQCoreApplication ()
      : ScopedApplication<QCoreApplication> (empty_argument_count (), nullptr)
  {
  }

  /**
   * @brief Starts the application with the arguments @p argv, which
   * are @p argc entries without the terminating null.
   *
   * The arguments must outlive this object.
   */
  ScopedQCoreApplication (int &argc, char ** argv)
      : ScopedApplication<QCoreApplication> (argc, argv)
  {
  }

private:
  // QCoreApplication keeps the argument count by reference
  static int &empty_argument_count ()
  {
    static int argc{};
    return argc;
  }
};
}
