#ifndef ISKRA_PARSER_H
#define ISKRA_PARSER_H

#include "ast.h"
#include "lexer.h"

Node* isk_parse(VM* vm, TokenArray* tokens, bool* ok);
Node* isk_parse_ex(VM* vm, TokenArray* tokens, const char* path, bool* ok);

#endif
