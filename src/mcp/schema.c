#include "mcp/schema.h"

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <stdio.h>
#include <string.h>

static constexpr int MAX_SCHEMA_DEPTH = 32;

static bool matches_type_name(yyjson_val *v, const char *t) {
    if (strcmp(t, "object") == 0) return yyjson_is_obj(v);
    if (strcmp(t, "array") == 0) return yyjson_is_arr(v);
    if (strcmp(t, "string") == 0) return yyjson_is_str(v);
    if (strcmp(t, "boolean") == 0) return yyjson_is_bool(v);
    if (strcmp(t, "null") == 0) return yyjson_is_null(v);
    if (strcmp(t, "integer") == 0) return yyjson_is_int(v);
    if (strcmp(t, "number") == 0) return yyjson_is_num(v);
    return true;
}

static yyjson_val *resolve_ref(yyjson_val *root_schema, const char *ref) {
    if (!ref) return nullptr;
    const char *prefix = nullptr;
    if (strncmp(ref, "#/$defs/", 8) == 0) prefix = "$defs";
    else if (strncmp(ref, "#/definitions/", 14) == 0) prefix = "definitions";
    else return nullptr;

    const char *name = ref + (prefix[0] == '$' ? 8 : 14);
    yyjson_val *defs = yyjson_obj_get(root_schema, prefix);
    if (!defs || !yyjson_is_obj(defs)) return nullptr;
    return yyjson_obj_get(defs, name);
}

static bool validate_node(yyjson_val *root_schema, yyjson_val *schema, yyjson_val *inst,
                          int depth, char *errbuf, size_t errcap) {
    if (depth > MAX_SCHEMA_DEPTH) {
        snprintf(errbuf, errcap, "schema depth exceeded");
        return false;
    }
    if (!schema || yyjson_is_true(schema)) return true;
    if (yyjson_is_false(schema)) {
        snprintf(errbuf, errcap, "schema is false");
        return false;
    }
    if (!yyjson_is_obj(schema)) return true;

    yyjson_val *ref = yyjson_obj_get(schema, "$ref");
    if (ref && yyjson_is_str(ref)) {
        yyjson_val *target = resolve_ref(root_schema, yyjson_get_str(ref));
        if (!target) {
            snprintf(errbuf, errcap, "unresolvable $ref: %s", yyjson_get_str(ref));
            return false;
        }
        return validate_node(root_schema, target, inst, depth + 1, errbuf, errcap);
    }

    yyjson_val *type_v = yyjson_obj_get(schema, "type");
    if (type_v) {
        if (yyjson_is_str(type_v)) {
            if (!matches_type_name(inst, yyjson_get_str(type_v))) {
                snprintf(errbuf, errcap, "type mismatch: expected %s", yyjson_get_str(type_v));
                return false;
            }
        } else if (yyjson_is_arr(type_v)) {
            bool any = false;
            size_t i, m;
            yyjson_val *it;
            yyjson_arr_foreach(type_v, i, m, it) {
                if (yyjson_is_str(it) && matches_type_name(inst, yyjson_get_str(it))) {
                    any = true;
                    break;
                }
            }
            if (!any) {
                snprintf(errbuf, errcap, "type mismatch against type union");
                return false;
            }
        }
    }

    yyjson_val *const_v = yyjson_obj_get(schema, "const");
    if (const_v && !yyjson_equals(const_v, inst)) {
        snprintf(errbuf, errcap, "value does not match const");
        return false;
    }

    yyjson_val *enum_v = yyjson_obj_get(schema, "enum");
    if (enum_v && yyjson_is_arr(enum_v)) {
        bool found = false;
        size_t i, m;
        yyjson_val *it;
        yyjson_arr_foreach(enum_v, i, m, it) {
            if (yyjson_equals(it, inst)) {
                found = true;
                break;
            }
        }
        if (!found) {
            snprintf(errbuf, errcap, "value not in enum");
            return false;
        }
    }

    if (yyjson_is_str(inst)) {
        size_t slen = yyjson_get_len(inst);
        yyjson_val *minl = yyjson_obj_get(schema, "minLength");
        yyjson_val *maxl = yyjson_obj_get(schema, "maxLength");
        if (minl && yyjson_is_uint(minl) && slen < yyjson_get_uint(minl)) {
            snprintf(errbuf, errcap, "string shorter than minLength");
            return false;
        }
        if (maxl && yyjson_is_uint(maxl) && slen > yyjson_get_uint(maxl)) {
            snprintf(errbuf, errcap, "string longer than maxLength");
            return false;
        }
        yyjson_val *pat = yyjson_obj_get(schema, "pattern");
        if (pat && yyjson_is_str(pat)) {
            int ec = 0;
            PCRE2_SIZE eo = 0;
            pcre2_code *re = pcre2_compile((PCRE2_SPTR)yyjson_get_str(pat), PCRE2_ZERO_TERMINATED,
                                           PCRE2_UTF, &ec, &eo, nullptr);
            if (re) {
                pcre2_match_data *md = pcre2_match_data_create_from_pattern(re, nullptr);
                pcre2_match_context *mc = pcre2_match_context_create(nullptr);
                pcre2_set_match_limit(mc, 10000);
                int rc = pcre2_match(re, (PCRE2_SPTR)yyjson_get_str(inst), slen, 0, 0, md, mc);
                pcre2_match_context_free(mc);
                pcre2_match_data_free(md);
                pcre2_code_free(re);
                if (rc < 0) {
                    snprintf(errbuf, errcap, "string does not match pattern");
                    return false;
                }
            }
        }
    }

    if (yyjson_is_num(inst)) {
        double num = yyjson_get_num(inst);
        yyjson_val *mn = yyjson_obj_get(schema, "minimum");
        yyjson_val *mx = yyjson_obj_get(schema, "maximum");
        if (mn && yyjson_is_num(mn) && num < yyjson_get_num(mn)) {
            snprintf(errbuf, errcap, "number below minimum");
            return false;
        }
        if (mx && yyjson_is_num(mx) && num > yyjson_get_num(mx)) {
            snprintf(errbuf, errcap, "number above maximum");
            return false;
        }
    }

    if (yyjson_is_arr(inst)) {
        size_t alen = yyjson_arr_size(inst);
        yyjson_val *mini = yyjson_obj_get(schema, "minItems");
        yyjson_val *maxi = yyjson_obj_get(schema, "maxItems");
        if (mini && yyjson_is_uint(mini) && alen < yyjson_get_uint(mini)) {
            snprintf(errbuf, errcap, "array shorter than minItems");
            return false;
        }
        if (maxi && yyjson_is_uint(maxi) && alen > yyjson_get_uint(maxi)) {
            snprintf(errbuf, errcap, "array longer than maxItems");
            return false;
        }
        yyjson_val *items = yyjson_obj_get(schema, "items");
        if (items && yyjson_is_obj(items)) {
            size_t i, m;
            yyjson_val *it;
            yyjson_arr_foreach(inst, i, m, it) {
                if (!validate_node(root_schema, items, it, depth + 1, errbuf, errcap)) return false;
            }
        }
    }

    if (yyjson_is_obj(inst)) {
        yyjson_val *req = yyjson_obj_get(schema, "required");
        if (req && yyjson_is_arr(req)) {
            size_t i, m;
            yyjson_val *rk;
            yyjson_arr_foreach(req, i, m, rk) {
                if (yyjson_is_str(rk) && !yyjson_obj_get(inst, yyjson_get_str(rk))) {
                    snprintf(errbuf, errcap, "missing required property '%s'", yyjson_get_str(rk));
                    return false;
                }
            }
        }
        yyjson_val *props = yyjson_obj_get(schema, "properties");
        yyjson_val *addl = yyjson_obj_get(schema, "additionalProperties");
        bool forbid_addl = (addl && yyjson_is_false(addl));

        yyjson_val *k, *v;
        size_t i, m;
        yyjson_obj_foreach(inst, i, m, k, v) {
            const char *kname = yyjson_get_str(k);
            yyjson_val *ps = (props && yyjson_is_obj(props)) ? yyjson_obj_get(props, kname) : nullptr;
            if (ps) {
                if (!validate_node(root_schema, ps, v, depth + 1, errbuf, errcap)) return false;
            } else if (forbid_addl) {
                snprintf(errbuf, errcap, "unexpected property '%s'", kname);
                return false;
            } else if (addl && yyjson_is_obj(addl)) {
                if (!validate_node(root_schema, addl, v, depth + 1, errbuf, errcap)) return false;
            }
        }
    }

    yyjson_val *any_of = yyjson_obj_get(schema, "anyOf");
    if (any_of && yyjson_is_arr(any_of)) {
        bool matched = false;
        char suberr[128] = {};
        size_t i, m;
        yyjson_val *sub;
        yyjson_arr_foreach(any_of, i, m, sub) {
            if (validate_node(root_schema, sub, inst, depth + 1, suberr, sizeof(suberr))) {
                matched = true;
                break;
            }
        }
        if (!matched) {
            snprintf(errbuf, errcap, "value did not satisfy anyOf");
            return false;
        }
    }

    yyjson_val *one_of = yyjson_obj_get(schema, "oneOf");
    if (one_of && yyjson_is_arr(one_of)) {
        int matches = 0;
        char suberr[128] = {};
        size_t i, m;
        yyjson_val *sub;
        yyjson_arr_foreach(one_of, i, m, sub) {
            if (validate_node(root_schema, sub, inst, depth + 1, suberr, sizeof(suberr))) {
                matches++;
            }
        }
        if (matches != 1) {
            snprintf(errbuf, errcap, "value matched %d oneOf branches (expected 1)", matches);
            return false;
        }
    }

    return true;
}

bool mcp_schema_validate(yyjson_val *root_schema, yyjson_val *instance,
                         char *errbuf, size_t errcap) {
    if (!root_schema || !instance) return true;
    return validate_node(root_schema, root_schema, instance, 0, errbuf, errcap);
}
