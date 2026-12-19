#ifndef MCP_CORE_LOG_H
#define MCP_CORE_LOG_H

void log_info(const char *component, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void log_error(const char *component, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

#endif
