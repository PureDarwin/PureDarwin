// CoreAnalytics.c - usage event reporting the developer tools call, there is no collector, so events are dropped
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// the names the tools bind, from their symbol tables. The arguments are an event name and its payload or a
// block that builds it, none of which is looked at
void AnalyticsSendEvent(void)
{
}

void AnalyticsSendEventLazy(void)
{
}

void analytics_send_event_lazy(void)
{
}
