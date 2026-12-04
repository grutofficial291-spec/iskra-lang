#ifndef ISKRA_LEXER_H
#define ISKRA_LEXER_H

#include "value.h"

typedef enum {
    TOK_EOF, TOK_NEWLINE, TOK_INDENT, TOK_DEDENT,
    TOK_NAME, TOK_INT, TOK_FLOAT, TOK_STRING, TOK_FSTRING,
    TOK_LET, TOK_FN, TOK_IF, TOK_ELIF, TOK_ELSE, TOK_WHILE, TOK_FOR, TOK_IN,
    TOK_RETURN, TOK_BREAK, TOK_CONTINUE, TOK_TRUE, TOK_FALSE, TOK_NIL,
    TOK_AND, TOK_OR, TOK_NOT, TOK_PASS, TOK_IMPORT,
    TOK_PLUS, TOK_MINUS, TOK_STAR, TOK_SLASH, TOK_SLASH_SLASH, TOK_PERCENT, TOK_STAR_STAR,
    TOK_EQ, TOK_EQ_EQ, TOK_BANG, TOK_BANG_EQ, TOK_LT, TOK_LT_EQ, TOK_GT, TOK_GT_EQ,
    TOK_PLUS_EQ, TOK_MINUS_EQ, TOK_STAR_EQ, TOK_SLASH_EQ, TOK_SLASH_SLASH_EQ,
    TOK_PERCENT_EQ, TOK_STAR_STAR_EQ,
    TOK_AMP, TOK_PIPE, TOK_CARET, TOK_TILDE, TOK_LT_LT, TOK_GT_GT,
    TOK_LPAREN, TOK_RPAREN, TOK_LBRACKET, TOK_RBRACKET, TOK_LBRACE, TOK_RBRACE,
    TOK_COMMA, TOK_COLON, TOK_DOT, TOK_SEMICOLON
} TokenType;

typedef struct Token {
    TokenType type;
    const char* start;
    int length;
    int line;
    Value literal;
} Token;

typedef struct TokenArray {
    Token* tokens;
    int count;
    int capacity;
    bool had_error;
    const char* source;
} TokenArray;

bool isk_tokenize(VM* vm, const char* source, TokenArray* out);
void isk_tokens_free(TokenArray* array);
const char* isk_token_name(TokenType type);

#endif
