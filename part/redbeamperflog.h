/*
    SPDX-FileCopyrightText: 2026 REDBEAM contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef REDBEAMPERFLOG_H
#define REDBEAMPERFLOG_H

#include <QElapsedTimer>
#include <QLoggingCategory>

/*
 * Lightweight jank tracing for the interactive canvas.
 *
 * Disabled by default. Enable per session with
 *     set QT_LOGGING_RULES=rb.perf.debug=true
 * (optionally together with QT_MESSAGE_PATTERN / qInstallMessageHandler
 * redirection to a file).
 *
 * A scope only logs when it overruns its budget, so an enabled session
 * surfaces the operations that actually cause stutter instead of flooding.
 * Header-only so it can be included from any existing translation unit
 * without build-system changes.
 */

inline const QLoggingCategory &rbPerfCategory()
{
    static const QLoggingCategory category("rb.perf", QtWarningMsg);
    return category;
}

class RedbeamPerfScope
{
public:
    explicit RedbeamPerfScope(const char *name, qint64 budgetMs = 8)
        : m_name(name)
        , m_budgetMs(budgetMs)
        , m_enabled(rbPerfCategory().isDebugEnabled())
    {
        if (m_enabled) {
            m_timer.start();
        }
    }

    RedbeamPerfScope(const RedbeamPerfScope &) = delete;
    RedbeamPerfScope &operator=(const RedbeamPerfScope &) = delete;

    ~RedbeamPerfScope()
    {
        if (!m_enabled) {
            return;
        }
        const qint64 microseconds = m_timer.nsecsElapsed() / 1000;
        if (microseconds >= m_budgetMs * 1000) {
            qCDebug(rbPerfCategory(), "%s %lld.%03lldms (budget %lldms)", m_name, microseconds / 1000, microseconds % 1000, m_budgetMs);
        }
    }

private:
    const char *m_name;
    const qint64 m_budgetMs;
    const bool m_enabled;
    QElapsedTimer m_timer;
};

#define RB_PERF_CONCAT_INNER(a, b) a##b
#define RB_PERF_CONCAT(a, b) RB_PERF_CONCAT_INNER(a, b)
/// Times the enclosing scope against a millisecond budget; logs only overruns.
#define RB_PERF_SCOPE(name, budgetMs) RedbeamPerfScope RB_PERF_CONCAT(rbPerfScope, __LINE__)((name), (budgetMs))

#endif
