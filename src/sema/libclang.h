// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <clang-c/Index.h>

// libclang, loaded at the first call of one of its functions, so that a run which asks it nothing, as a check whose
// answers the header cache holds, does not pay for loading it. Every file that calls it includes this one, not
// libclang's own header; a function missing in COVE_LIBCLANG_FUNCTIONS is an undefined symbol when cove is linked.

namespace cove {

/** The address of libclang's function `name`; ends cove with an error when the library cannot be loaded. */
void *libclang_function(const char *name);

template <typename F> struct LibclangFunction;

/** A function of libclang under its own name, which hides the declaration of libclang's header in cove's code. */
template <typename R, typename... A> struct LibclangFunction<R(A...)> {
    const char *name;
    R (*found)(A...) = nullptr;  // once it is called

    R operator()(A... arguments) {
        found = found != nullptr ? found : reinterpret_cast<R (*)(A...)>(libclang_function(name));

        return found(arguments...);
    }
};

/** Each function of libclang that cove calls, to `X`. */
#define COVE_LIBCLANG_FUNCTIONS(X) \
    X(clang_Cursor_Evaluate) X(clang_Cursor_getArgument) X(clang_Cursor_getNumArguments) \
    X(clang_Cursor_getTranslationUnit) X(clang_Cursor_hasAttrs) X(clang_Cursor_isAnonymous) \
    X(clang_Cursor_isAnonymousRecordDecl) X(clang_Cursor_isBitField) X(clang_Cursor_isMacroFunctionLike) \
    X(clang_Cursor_isNull) X(clang_EvalResult_dispose) X(clang_EvalResult_getAsLongLong) X(clang_EvalResult_getAsStr) \
    X(clang_EvalResult_getAsUnsigned) X(clang_EvalResult_getKind) X(clang_EvalResult_isUnsignedInt) \
    X(clang_Location_isInSystemHeader) X(clang_PrintingPolicy_dispose) X(clang_PrintingPolicy_setProperty) \
    X(clang_TargetInfo_dispose) X(clang_TargetInfo_getTriple) X(clang_Type_getNamedType) X(clang_Type_getSizeOf) \
    X(clang_Type_getOffsetOf) X(clang_Type_getAlignOf) X(clang_getFieldDeclBitWidth) \
    X(clang_Type_getValueType) X(clang_Type_visitFields) X(clang_createIndex) X(clang_createIndexWithOptions) \
    X(clang_defaultReparseOptions) X(clang_disposeDiagnostic) X(clang_disposeIndex) X(clang_disposeString) \
    X(clang_disposeTokens) X(clang_disposeTranslationUnit) X(clang_equalCursors) X(clang_equalLocations) \
    X(clang_getArgType) X(clang_getArrayElementType) X(clang_getArraySize) X(clang_getCString) \
    X(clang_getBinaryOperatorKindSpelling) X(clang_getCanonicalType) X(clang_getChildDiagnostics) \
    X(clang_getCursorBinaryOperatorKind) X(clang_getCursorDefinition) X(clang_getCursorExtent) X(clang_getCursorKind) \
    X(clang_getCursorLinkage) X(clang_getCursorLocation) X(clang_getCursorPrettyPrinted) \
    X(clang_getCursorPrintingPolicy) X(clang_getCursorReferenced) X(clang_getCursorSemanticParent) \
    X(clang_getCursorSpelling) X(clang_getCursorType) X(clang_getCursorUSR) X(clang_getCursorUnaryOperatorKind) \
    X(clang_getDiagnostic) X(clang_getDiagnosticInSet) X(clang_getDiagnosticLocation) X(clang_getDiagnosticNumRanges) \
    X(clang_getDiagnosticOption) X(clang_getDiagnosticRange) X(clang_getDiagnosticSeverity) \
    X(clang_getDiagnosticSpelling) X(clang_getElementType) \
    X(clang_getEnumConstantDeclUnsignedValue) X(clang_getEnumConstantDeclValue) X(clang_getEnumDeclIntegerType) \
    X(clang_getExpansionLocation) X(clang_getFile) X(clang_getFileContents) X(clang_getFileLocation) \
    X(clang_getFileName) X(clang_getFileUniqueID) X(clang_getIncludedFile) X(clang_getInclusions) X(clang_getLocation) \
    X(clang_getLocationForOffset) X(clang_getNumArgTypes) X(clang_getNumDiagnostics) X(clang_getNumElements) \
    X(clang_getPointeeType) X(clang_getPresumedLocation) X(clang_getRange) X(clang_getRangeEnd) X(clang_getRangeStart) \
    X(clang_getResultType) X(clang_getSpellingLocation) X(clang_getToken) X(clang_getTokenExtent) \
    X(clang_getTokenKind) X(clang_getTokenLocation) X(clang_getTokenSpelling) X(clang_getTranslationUnitCursor) \
    X(clang_getTranslationUnitTargetInfo) X(clang_getTypeDeclaration) X(clang_getTypeSpelling) \
    X(clang_getTypedefDeclUnderlyingType) X(clang_getUnqualifiedType) X(clang_isBeforeInTranslationUnit) \
    X(clang_isConstQualifiedType) X(clang_isCursorDefinition) X(clang_isDeclaration) X(clang_isFunctionTypeVariadic) \
    X(clang_isInvalidDeclaration) X(clang_isPreprocessing) X(clang_isRestrictQualifiedType) \
    X(clang_isVolatileQualifiedType) X(clang_parseTranslationUnit2) X(clang_reparseTranslationUnit) X(clang_tokenize) \
    X(clang_visitChildren)

#define COVE_LIBCLANG_FUNCTION(NAME) inline constinit LibclangFunction<decltype(::NAME)> NAME{#NAME};
COVE_LIBCLANG_FUNCTIONS(COVE_LIBCLANG_FUNCTION)

} // namespace cove
