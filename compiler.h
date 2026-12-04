#ifndef ISKRA_COMPILER_H
#define ISKRA_COMPILER_H

#include "ast.h"
#include "value.h"

ObjFunction* isk_compile(VM* vm, Node* program, bool* ok);

#endif
