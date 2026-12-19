#ifndef MCP_SCHEMA_H
#define MCP_SCHEMA_H

#include <stdbool.h>
#include <stddef.h>
#include <yyjson.h>

/* Lightweight JSON Schema validator (subset covering Draft 2020-12 / Draft-07 tool contracts):
   type, required, properties, additionalProperties, enum, const, minimum, maximum,
   minLength, maxLength, items, minItems, maxItems, anyOf, oneOf, pattern (PCRE2), local $defs/$ref. */
bool mcp_schema_validate(yyjson_val *root_schema, yyjson_val *instance,
                         char *errbuf, size_t errcap);

#endif
