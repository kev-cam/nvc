//
//  Copyright (C) 2014-2025  Nick Gasson
//
//  This program is free software: you can redistribute it and/or modify
//  it under the terms of the GNU General Public License as published by
//  the Free Software Foundation, either version 3 of the License, or
//  (at your option) any later version.
//
//  This program is distributed in the hope that it will be useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//  GNU General Public License for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program.  If not, see <http://www.gnu.org/licenses/>.
//

#include "util.h"
#include "array.h"
#include "common.h"
#include "diag.h"
#include "hash.h"
#include "jit/jit-ffi.h"
#include "jit/jit-layout.h"
#include "jit/jit.h"
#include "lib.h"
#include "option.h"
#include "rt/model.h"
#include "rt/rt.h"
#include "rt/structs.h"
#include "tree.h"
#include "type.h"
#include "vhpi/vhpi-macros.h"
#include "vhpi/vhpi-util.h"

#include <assert.h>
#include <math.h>
#include <inttypes.h>
#include <ctype.h>
#include <string.h>
#include <stdlib.h>

typedef vhpiCharT      *vhpiStringT;
typedef vhpiSmallEnumT  vhpiBooleanT;

typedef struct {
   vhpiClassKindT kind;
   loc_t          loc;
} c_vhpiObject;

typedef struct {
   c_vhpiObject object;
   uint32_t     refcount;
} c_refcounted;

typedef struct {
   unsigned       count;
   unsigned       limit;
   c_vhpiObject **items;
} vhpiObjectListT;

typedef A(vhpiHandleT) vhpiHandleListT;

typedef void (*vhpiLazyFnT)(c_vhpiObject *);

typedef struct {
   vhpiLazyFnT     fn;
   vhpiObjectListT list;
} vhpiLazyListT;

typedef struct {
   c_vhpiObject object;
   vhpiStringT  StrVal;
} c_argv;

DEF_CLASS(argv, vhpiArgvK, object);

typedef struct {
   c_vhpiObject      object;
   vhpiObjectListT   argv;
} c_tool;

DEF_CLASS(tool, vhpiToolK, object);

typedef struct tag_abstractRegion c_abstractRegion;
typedef struct tag_expr c_expr;

typedef struct tag_abstractRegion {
   c_vhpiObject      object;
   tree_t            tree;
   rt_scope_t       *scope;
   vhpiLazyListT     decls;
   vhpiLazyListT     stmts;
   c_abstractRegion *UpperRegion;
   vhpiIntT          LineOffset;
   vhpiIntT          LineNo;
   vhpiStringT       FileName;
   vhpiStringT       DefName;
   vhpiStringT       CaseName;
   vhpiStringT       Name;
   vhpiStringT       FullCaseName;
   vhpiStringT       FullName;
   jit_handle_t      handle;
} c_abstractRegion;

typedef struct {
   c_vhpiObject      object;
   type_t            type;
   tree_t            tree;
   c_abstractRegion *ImmRegion;
   vhpiIntT          LineOffset;
   vhpiIntT          LineNo;
   vhpiStringT       FileName;
   vhpiStringT       DefName;
   vhpiStringT       CaseName;
   vhpiStringT       Name;
   vhpiStringT       FullCaseName;
   vhpiStringT       FullName;
} c_abstractDecl;

typedef struct {
   c_vhpiObject  object;
   c_expr       *LeftExpr;
   c_expr       *RightExpr;
   vhpiBooleanT  Staticness;
   vhpiBooleanT  IsUnconstrained;
   vhpiBooleanT  IsNull;
   vhpiBooleanT  IsUp;
   vhpiBooleanT  IsDiscrete;
} c_range;

typedef struct {
   c_range   range;
   vhpiPhysT PhysLeftBound;
   vhpiPhysT PhysRightBound;
} c_physRange;

DEF_CLASS(physRange, vhpiPhysRangeK, range.object);

typedef struct {
   c_range      range;
   vhpiLongIntT LeftBound;
   vhpiLongIntT RightBound;
} c_intRange;

DEF_CLASS(intRange, vhpiIntRangeK, range.object);

typedef struct {
   c_range   range;
   vhpiRealT FloatLeftBound;
   vhpiRealT FloatRightBound;
} c_floatRange;

DEF_CLASS(floatRange, vhpiFloatRangeK, range.object);

typedef struct tag_typeDecl c_typeDecl;

typedef struct tag_typeDecl {
   c_abstractDecl  decl;
   type_t          type;
   c_typeDecl     *BaseType;
   vhpiFormatT     format;
   const char     *map_str;
   vhpiIntT        numElems;
   vhpiBooleanT    IsAnonymous;
   vhpiBooleanT    IsComposite;
   vhpiBooleanT    IsScalar;
   vhpiBooleanT    IsUnconstrained;
   bool            homogeneous;
   bool            wrapped;
   uint8_t         size;
} c_typeDecl;

typedef struct {
   c_typeDecl      typeDecl;
   vhpiObjectListT Constraints;
   vhpiBooleanT    isResolved;
} c_subTypeDecl;

DEF_CLASS(subTypeDecl, vhpiSubtypeDeclK, typeDecl.decl.object);

typedef struct {
   c_typeDecl typeDecl;
} c_scalarTypeDecl;

typedef struct {
   c_typeDecl typeDecl;
} c_compositeTypeDecl;

typedef struct {
   c_scalarTypeDecl scalar;
   c_range         *constraint;
} c_intTypeDecl;

DEF_CLASS(intTypeDecl, vhpiIntTypeDeclK, scalar.typeDecl.decl.object);

typedef struct {
   c_scalarTypeDecl scalar;
   vhpiLazyListT    EnumLiterals;
} c_enumTypeDecl;

DEF_CLASS(enumTypeDecl, vhpiEnumTypeDeclK, scalar.typeDecl.decl.object);

typedef struct {
   c_scalarTypeDecl scalar;
   c_range         *constraint;
} c_physTypeDecl;

DEF_CLASS(physTypeDecl, vhpiPhysTypeDeclK, scalar.typeDecl.decl.object);

typedef struct {
   c_scalarTypeDecl scalar;
   c_range         *constraint;
} c_floatTypeDecl;

typedef struct {
   c_typeDecl  typeDecl;
   c_typeDecl *ValType;
} c_accessTypeDecl;

DEF_CLASS(accessTypeDecl, vhpiAccessTypeDeclK, typeDecl.decl.object);

typedef struct {
   c_typeDecl  typeDecl;
   c_typeDecl *ValType;
} c_fileTypeDecl;

DEF_CLASS(fileTypeDecl, vhpiFileTypeDeclK, typeDecl.decl.object);

typedef struct {
   c_compositeTypeDecl composite;
   c_typeDecl         *ElemType;
   vhpiIntT            NumDimensions;
   vhpiObjectListT     Constraints;
} c_arrayTypeDecl;

DEF_CLASS(arrayTypeDecl, vhpiArrayTypeDeclK, composite.typeDecl.decl.object);

typedef struct {
   c_compositeTypeDecl composite;
   vhpiLazyListT       RecordElems;
} c_recordTypeDecl;

DEF_CLASS(recordTypeDecl, vhpiRecordTypeDeclK, composite.typeDecl.decl.object);

typedef struct {
   c_abstractDecl  decl;
   c_typeDecl     *Type;
   c_abstractDecl *parent;
   vhpiIntT        Position;
} c_elemDecl;

DEF_CLASS(elemDecl, vhpiElemDeclK, decl.object);

typedef struct {
   c_abstractDecl   decl;
   vhpiLazyListT    IndexedNames;
   vhpiLazyListT    SelectedNames;
   c_typeDecl      *Type;
   vhpiIntT         Access;
   vhpiStaticnessT  Staticness;
   vhpiBooleanT     IsDynamic;
   rt_signal_t     *signal;
   rt_scope_t      *scope;
} c_objDecl;

typedef struct {
   c_objDecl    objDecl;
   vhpiSigKindT SigKind;
   vhpiBooleanT IsGuarded;
} c_sigDecl;

DEF_CLASS(sigDecl, vhpiSigDeclK, objDecl.decl.object);

typedef struct {
   c_objDecl    objDecl;
   vhpiSigKindT SigKind;
   vhpiBooleanT IsProtectedType;
   vhpiBooleanT IsShared;
} c_varDecl;

DEF_CLASS(varDecl, vhpiVarDeclK, objDecl.decl.object);

typedef struct {
   c_vhpiObject    object;
   tree_t          tree;
   vhpiObjectListT Params;
} c_subpDecl;

typedef struct {
   c_subpDecl    subpDecl;
   c_typeDecl   *ReturnType;
   vhpiBooleanT  IsPure;
} c_funcDecl;

DEF_CLASS(funcDecl, vhpiFuncDeclK, subpDecl.object);

typedef struct {
   c_subpDecl subpDecl;
} c_procDecl;

DEF_CLASS(procDecl, vhpiProcDeclK, subpDecl.object);

typedef struct {
   c_objDecl   objDecl;
   vhpiIntT    Position;
   unsigned    argslot;
} c_interfaceDecl;

typedef struct {
   c_interfaceDecl interface;
   vhpiModeT       Mode;
   vhpiBooleanT    IsLocal;
   vhpiBooleanT    IsOpen;
   vhpiSigKindT    SigKind;
} c_portDecl;

DEF_CLASS(portDecl, vhpiPortDeclK, interface.objDecl.decl.object);

typedef struct {
   c_interfaceDecl interface;
   vhpiModeT       Mode;
   vhpiBooleanT    IsLocal;
   vhpiBooleanT    IsVital;
} c_genericDecl;

DEF_CLASS(genericDecl, vhpiGenericDeclK, interface.objDecl.decl.object);

typedef struct {
   c_interfaceDecl interface;
   vhpiModeT       Mode;
} c_constParamDecl;

DEF_CLASS(constParamDecl, vhpiConstParamDeclK, interface.objDecl.decl.object);

typedef struct {
   c_interfaceDecl interface;
   vhpiModeT       Mode;
} c_varParamDecl;

DEF_CLASS(varParamDecl, vhpiVarParamDeclK, interface.objDecl.decl.object);

typedef struct {
   c_objDecl    objDecl;
   vhpiBooleanT IsDeferred;
} c_constDecl;

DEF_CLASS(constDecl, vhpiConstDeclK, objDecl.decl.object);

typedef struct {
   c_abstractDecl  decl;
   vhpiStringT     StrVal;
   vhpiStringT     SignatureName;
   c_enumTypeDecl *Type;
   vhpiIntT        Position;
} c_enumLiteral;

DEF_CLASS(enumLiteral, vhpiEnumLiteralK, decl.object);

typedef struct tag_expr {
   c_vhpiObject     object;
   c_typeDecl      *Type;
   vhpiStaticnessT  Staticness;
} c_expr;

typedef struct {
   c_expr expr;
} c_literal;

typedef struct {
   c_literal    literal;
   vhpiLongIntT IntVal;
} c_intLiteral;

typedef struct {
   c_literal literal;
   vhpiPhysT PhysVal;
} c_physLiteral;

typedef struct {
   c_expr        expr;
   vhpiLazyListT IndexedNames;
   vhpiLazyListT SelectedNames;
   vhpiStringT   FullCaseName;
   vhpiStringT   CaseName;
   vhpiStringT   FullName;
   vhpiStringT   Name;
   vhpiStringT   DefName;
   vhpiAccessT   Access;
} c_name;

typedef struct {
   c_name        name;
   c_vhpiObject *Prefix;
   rt_signal_t  *signal;
   rt_scope_t   *scope;
} c_prefixedName;

typedef struct {
   c_prefixedName prefixedName;
   vhpiIntT       BaseIndex;
   int            offset;
} c_indexedName;

DEF_CLASS(indexedName, vhpiIndexedNameK, prefixedName.name.expr.object);

typedef struct {
   c_prefixedName  prefixedName;
   c_elemDecl     *Suffix;
} c_selectedName;

DEF_CLASS(selectedName, vhpiSelectedNameK, prefixedName.name.expr.object);

typedef struct {
   c_abstractRegion region;
   vhpiStringT      CaseName;
   vhpiStringT      Name;
   vhpiStringT      UnitName;
   vhpiObjectListT  DepUnits;
} c_designUnit;

typedef struct {
   c_designUnit    designUnit;
   c_designUnit   *PrimaryUnit;
} c_secondaryUnit;

DEF_CLASS(secondaryUnit, vhpiArchBodyK, designUnit.region.object);

typedef struct {
   c_designUnit    designUnit;
   vhpiObjectListT ports;
} c_entityDecl;

typedef struct {
   c_designUnit designUnit;
} c_packDecl;

typedef struct {
   c_abstractRegion  region;
   c_designUnit     *DesignUnit;
} c_designInstUnit;

typedef struct {
   c_designInstUnit designInstUnit;
} c_rootInst;

DEF_CLASS(rootInst, vhpiRootInstK, designInstUnit.region.object);

typedef struct {
   c_designInstUnit designInstUnit;
} c_packInst;

DEF_CLASS(packInst, vhpiPackInstK, designInstUnit.region.object);

typedef struct {
   vhpiBooleanT IsSeqStmt;
   vhpiStringT  LabelName;
} c_stmt;

typedef struct {
   c_designInstUnit designInstUnit;
   c_stmt           stmt;
} c_compInstStmt;

DEF_CLASS(compInstStmt, vhpiCompInstStmtK, designInstUnit.region.object);

typedef struct {
   c_abstractRegion region;
   c_stmt           stmt;
   vhpiBooleanT     IsGuarded;
} c_blockStmt;

DEF_CLASS(blockStmt, vhpiBlockStmtK, region.object);

typedef struct {
   c_abstractRegion region;
   c_stmt           stmt;
   vhpiIntT         GenerateIndex;
   c_constDecl     *ParamDecl;
} c_forGenerate;

DEF_CLASS(forGenerate, vhpiForGenerateK, region.object);

typedef struct {
   c_abstractRegion region;
   c_stmt           stmt;
} c_ifGenerate;

DEF_CLASS(ifGenerate, vhpiIfGenerateK, region.object);

typedef struct {
   c_refcounted  refcounted;
   vhpiStateT    State;
   vhpiEnumT     Reason;
   vhpiCbDataT   data;
   vhpiHandleT   handle;
   rt_watch_t   *watch;
} c_callback;

DEF_CLASS(callback, vhpiCallbackK, refcounted.object);

typedef void *(*vhpiFilterT)(c_vhpiObject *);

typedef struct {
   c_refcounted     refcounted;
   vhpiObjectListT *list;
   c_vhpiObject    *single;
   uint32_t         pos;
   vhpiFilterT      filter;
} c_iterator;

DEF_CLASS(iterator, vhpiIteratorK, refcounted.object);

typedef struct {
   c_vhpiObject      object;
   vhpiForeignDataT  data;
   c_subpDecl       *decl;
   vhpiHandleT       handle;
} c_foreignf;

DEF_CLASS(foreignf, vhpiForeignfK, object);

#define HANDLE_BITS      (sizeof(vhpiHandleT) * 8)
#define HANDLE_MAX_INDEX ((UINT64_C(1) << (HANDLE_BITS / 2)) - 1)

typedef enum {
   HANDLE_USER,
   HANDLE_INTERNAL,
} handle_kind_t;

typedef struct {
   c_vhpiObject *obj;
   handle_kind_t kind;
   uint32_t      generation;
} handle_slot_t;

STATIC_ASSERT(sizeof(handle_slot_t) <= 16);

typedef struct _vhpi_context {
   c_tool          *tool;
   c_rootInst      *root;
   tree_t           vlog_top;   // The top-level unit is a Verilog module: no root
   vhpiObjectListT  packages;
   shash_t         *strtab;
   rt_model_t      *model;
   hash_t          *objcache;
   tree_t           top;
   jit_t           *jit;
   handle_slot_t   *handles;
   unsigned         num_handles;
   unsigned         free_hint;
   vhpiObjectListT  foreignfs;
   jit_scalar_t    *args;
   tlab_t          *tlab;
   vhpiHandleListT  callbacks;
   mem_pool_t      *pool;
   vhpiObjectListT  recycle;
   hash_t          *declsets;   // Region -> hset_t of its ports and decls
} vhpi_context_t;

static c_typeDecl *cached_typeDecl(type_t type, c_vhpiObject *obj);
static c_designUnit *cached_designUnit(tree_t t);
static c_typeDecl *build_dynamicSubtype(c_typeDecl *base, void *ptr,
                                        vhpiClassKindT kind,
                                        c_abstractRegion *region);
static void *vhpi_get_value_ptr(c_vhpiObject *obj);
static vhpiClassKindT vhpi_get_prefix_kind(c_vhpiObject *obj);
static vhpiStringT vhpi_get_case_name(c_vhpiObject *obj);
static vhpiStringT vhpi_get_full_case_name(c_vhpiObject *obj);
static void vhpi_lazy_decls(c_vhpiObject *obj);
static void vhpi_lazy_selected_names(c_vhpiObject *obj);
static void vhpi_lazy_indexed_names(c_vhpiObject *obj);
static void vhpi_lazy_enum_literals(c_vhpiObject *obj);
static void vhpi_lazy_fields(c_vhpiObject *obj);
static const char *handle_pp(vhpiHandleT handle);
static c_refcounted *is_refcounted(c_vhpiObject *obj);

static vhpi_context_t *global_context = NULL;   // TODO: thread local

static const vhpiModeT mode_map[] = {
   vhpiInMode, vhpiInMode, vhpiOutMode, vhpiInoutMode, vhpiBufferMode,
   vhpiLinkageMode, vhpiLinkageMode /* view */, vhpiLinkageMode /* view */
};

static inline vhpi_context_t *vhpi_context(void)
{
   assert(global_context != NULL);
   return global_context;
}

static handle_slot_t *decode_handle(vhpi_context_t *c, vhpiHandleT handle)
{
   const uintptr_t bits = (uintptr_t)handle;
   const uint32_t index = bits & HANDLE_MAX_INDEX;
   const uint32_t generation = bits >> HANDLE_BITS/2;

   if (handle == NULL || index >= c->num_handles)
      return NULL;

   handle_slot_t *slot = &(c->handles[index]);
   if (slot->obj == NULL)
      return NULL;
   else if (slot->generation != generation)
      return NULL;   // Use-after-free

   return slot;
}

static inline vhpiHandleT encode_handle(handle_slot_t *slot, uint32_t index)
{
   const uintptr_t bits = (uintptr_t)slot->generation << HANDLE_BITS/2 | index;
   return (vhpiHandleT)bits;
}

static vhpiHandleT handle_for(c_vhpiObject *obj, handle_kind_t kind)
{
   assert(obj != NULL);

   vhpi_context_t *c = vhpi_context();

   uint32_t index = c->free_hint;
   if (index >= c->num_handles || c->handles[index].obj != NULL) {
      for (index = 0; index < c->num_handles; index++) {
         if (c->handles[index].obj == NULL
             && c->handles[index].generation < HANDLE_MAX_INDEX)
            break;
      }
   }

   if (unlikely(index > HANDLE_MAX_INDEX)) {
      vhpi_error(vhpiFailure, NULL, "too many active handles");
      return NULL;
   }
   else if (index == c->num_handles) {
      const int new_size = MAX(c->num_handles * 2, 128);
      c->handles = xrealloc_array(c->handles, new_size, sizeof(handle_slot_t));
      c->num_handles = new_size;

      for (int i = index; i < new_size; i++) {
         c->handles[i].obj = NULL;
         c->handles[i].generation = 1;
      }
   }

   handle_slot_t *slot = &(c->handles[index]);
   slot->obj  = obj;
   slot->kind = kind;

   c->free_hint = index + 1;

   c_refcounted *rc = is_refcounted(obj);
   if (rc != NULL)
      rc->refcount++;

   return encode_handle(slot, index);
}

static inline vhpiHandleT user_handle_for(c_vhpiObject *obj)
{
   return handle_for(obj, HANDLE_USER);
}

static inline vhpiHandleT internal_handle_for(c_vhpiObject *obj)
{
   return handle_for(obj, HANDLE_INTERNAL);
}

static void drop_handle(vhpi_context_t *c, vhpiHandleT handle)
{
   handle_slot_t *slot = decode_handle(c, handle);
   if (slot == NULL)
      return;

   c_vhpiObject *obj = slot->obj;
   slot->obj = NULL;
   slot->generation++;

   c->free_hint = slot - c->handles;

   c_refcounted *rc = is_refcounted(obj);
   if (rc != NULL) {
      assert(rc->refcount > 0);
      if (--(rc->refcount) == 0)
         APUSH(c->recycle, obj);
   }
}

static inline c_vhpiObject *from_handle(vhpiHandleT handle)
{
   handle_slot_t *slot = decode_handle(vhpi_context(), handle);
   if (likely(slot != NULL))
      return slot->obj;

   vhpi_error(vhpiError, NULL, "invalid handle %p", handle);
   return NULL;
}

static c_refcounted *is_refcounted(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiCallbackK:
   case vhpiIteratorK:
      return container_of(obj, c_refcounted, object);
   default:
      return NULL;
   }
}

static c_abstractRegion *is_abstractRegion(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiRootInstK:
   case vhpiBlockStmtK:
   case vhpiCompInstStmtK:
   case vhpiForGenerateK:
   case vhpiIfGenerateK:
   case vhpiPackInstK:
   case vhpiEntityDeclK:
   case vhpiArchBodyK:
   case vhpiPackDeclK:
      return container_of(obj, c_abstractRegion, object);
   default:
      return NULL;
   }
}

static c_abstractDecl *is_abstractDecl(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiSigDeclK:
   case vhpiPortDeclK:
   case vhpiEnumLiteralK:
   case vhpiIntTypeDeclK:
   case vhpiEnumTypeDeclK:
   case vhpiPhysTypeDeclK:
   case vhpiFloatTypeDeclK:
   case vhpiArrayTypeDeclK:
   case vhpiRecordTypeDeclK:
   case vhpiAccessTypeDeclK:
   case vhpiFileTypeDeclK:
   case vhpiSubtypeDeclK:
   case vhpiElemDeclK:
   case vhpiGenericDeclK:
   case vhpiConstDeclK:
   case vhpiConstParamDeclK:
   case vhpiSigParamDeclK:
   case vhpiVarParamDeclK:
      return container_of(obj, c_abstractDecl, object);
   default:
      return NULL;
   }
}

static c_objDecl *is_objDecl(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiSigDeclK:
   case vhpiPortDeclK:
   case vhpiGenericDeclK:
   case vhpiConstDeclK:
   case vhpiConstParamDeclK:
   case vhpiVarParamDeclK:
   case vhpiSigParamDeclK:
      return container_of(obj, c_objDecl, decl.object);
   default:
      return NULL;
   }
}

static c_objDecl *cast_objDecl(c_vhpiObject *obj)
{
   c_objDecl *od = is_objDecl(obj);
   if (od == NULL)
      vhpi_error(vhpiError, &(obj->loc), "class kind %s is not an object "
                 "declaration", vhpi_class_str(obj->kind));
   return od;
}

static c_interfaceDecl *is_interfaceDecl(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiPortDeclK:
   case vhpiGenericDeclK:
   case vhpiConstParamDeclK:
   case vhpiSigParamDeclK:
   case vhpiVarParamDeclK:
      return container_of(obj, c_interfaceDecl, objDecl.decl.object);
   default:
      return NULL;
   }
}

static c_range *is_range(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiPhysRangeK:
   case vhpiIntRangeK:
      return container_of(obj, c_range, object);
   default:
      return NULL;
   }
}

static c_subpDecl *is_subpDecl(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiFuncDeclK:
   case vhpiProcDeclK:
      return container_of(obj, c_subpDecl, object);
   default:
      return NULL;
   }
}
static c_typeDecl *is_typeDecl(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiSubtypeDeclK:
   case vhpiIntTypeDeclK:
   case vhpiEnumTypeDeclK:
   case vhpiPhysTypeDeclK:
   case vhpiArrayTypeDeclK:
   case vhpiRecordTypeDeclK:
   case vhpiAccessTypeDeclK:
   case vhpiFileTypeDeclK:
      return container_of(obj, c_typeDecl, decl.object);
   default:
      return NULL;
   }
}

static c_compositeTypeDecl *is_compositeTypeDecl(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiArrayTypeDeclK:
   case vhpiRecordTypeDeclK:
      return container_of(obj, c_compositeTypeDecl, typeDecl.decl.object);
   default:
      return NULL;
   }
}

static c_expr *is_expr(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiIndexedNameK:
   case vhpiSelectedNameK:
      return container_of(obj, c_expr, object);
   default:
      return NULL;
   }
}

static c_expr *cast_expr(c_vhpiObject *obj)
{
   c_expr *e = is_expr(obj);
   if (e == NULL)
      vhpi_error(vhpiError, &(obj->loc), "class kind %s is not an expression",
                 vhpi_class_str(obj->kind));

   return e;
}

static c_stmt *is_stmt(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiBlockStmtK:
      return &(container_of(obj, c_blockStmt, region.object)->stmt);
   case vhpiCompInstStmtK:
      return &(container_of(obj, c_compInstStmt,
                            designInstUnit.region.object)->stmt);
   case vhpiForGenerateK:
      return &(container_of(obj, c_forGenerate, region.object)->stmt);
   case vhpiIfGenerateK:
      return &(container_of(obj, c_ifGenerate, region.object)->stmt);
   default:
      return NULL;
   }
}

static c_name *is_name(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiIndexedNameK:
   case vhpiSelectedNameK:
      return container_of(obj, c_name, expr.object);
   default:
      return NULL;
   }
}

static c_prefixedName *is_prefixedName(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiIndexedNameK:
   case vhpiSelectedNameK:
      return container_of(obj, c_prefixedName, name.expr.object);
   default:
      return NULL;
   }
}

static c_prefixedName *cast_prefixedName(c_vhpiObject *obj)
{
   c_prefixedName *pn = is_prefixedName(obj);
   if (pn == NULL)
      vhpi_error(vhpiError, &(obj->loc), "class kind %s is not a prefixed name",
                 vhpi_class_str(obj->kind));
   return pn;
}

static c_designUnit *is_designUnit(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiArchBodyK:
   case vhpiEntityDeclK:
   case vhpiVerilogModuleK:
      return container_of(obj, c_designUnit, region.object);
   default:
      return NULL;
   }
}

static c_designInstUnit *cast_designInstUnit(c_vhpiObject *obj)
{
   switch (obj->kind) {
   case vhpiRootInstK:
   case vhpiCompInstStmtK:
   case vhpiPackInstK:
      return container_of(obj, c_designInstUnit, region.object);
   default:
      vhpi_error(vhpiError, &(obj->loc), "class kind %s is not an instance of "
                 "a design unit", vhpi_class_str(obj->kind));
      return NULL;
   }
}

static void handle_pp_r(vhpiHandleT handle, text_buf_t *tb)
{
   if (handle == NULL) {
      tb_cat(tb, "NULL");
      return;
   }

   tb_printf(tb, "%p:{", handle);

   handle_slot_t *slot = decode_handle(vhpi_context(), handle);
   if (slot == NULL)
      tb_cat(tb, "INVALID");
   else {
      c_vhpiObject *obj = slot->obj;
      tb_cat(tb, vhpi_class_str(obj->kind));

      c_abstractDecl *decl = is_abstractDecl(obj);
      if (decl != NULL)
         tb_printf(tb, " Name=%s", vhpi_get_case_name(obj));

      c_name *n = is_name(obj);
      if (n != NULL)
         tb_printf(tb, " Name=%s", vhpi_get_case_name(obj));

      c_iterator *it = is_iterator(obj);
      if (it != NULL && it->list != NULL)
         tb_printf(tb, " pos=%d/%d", it->pos, it->list->count);

      c_callback *cb = is_callback(obj);
      if (cb != NULL)
         tb_printf(tb, " Reason=%s State=%s", vhpi_cb_reason_str(cb->Reason),
                   vhpi_state_str(cb->State));

      c_range *r = is_range(obj);
      if (r != NULL)
         tb_printf(tb, " IsNull=%d IsUp=%d IsUnconstrained=%d",
                   r->IsNull, r->IsUp, r->IsUnconstrained);
   }

   tb_append(tb, '}');
}

static const char *handle_pp(vhpiHandleT handle)
{
   static __thread text_buf_t *tb = NULL;
   if (tb == NULL)
      tb = tb_new();

   tb_rewind(tb);
   handle_pp_r(handle, tb);
   return tb_get(tb);
}

static const char *cb_data_pp(const vhpiCbDataT *data)
{
   static __thread text_buf_t *tb = NULL;
   if (tb == NULL)
      tb = tb_new();

   tb_rewind(tb);
   tb_printf(tb, "{reason=%s obj=", vhpi_cb_reason_str(data->reason));
   handle_pp_r(data->obj, tb);
   tb_printf(tb, " cb_rtn=%p user_data=%p}", data->cb_rtn, data->user_data);

   return tb_get(tb);
}

static void *new_object(size_t size, vhpiClassKindT class)
{
   assert(size >= sizeof(c_vhpiObject));

   c_vhpiObject *obj = pool_calloc(vhpi_context()->pool, size);
   obj->kind = class;
   obj->loc = LOC_INVALID;

   return obj;
}

static void *recyle_object(size_t size, vhpiClassKindT class)
{
   vhpi_context_t *c = vhpi_context();

   for (int i = 0; i < c->recycle.count; i++) {
      c_vhpiObject *obj = c->recycle.items[i];
      if (obj->kind == class) {
         for (int j = i; j < c->recycle.count - 1; j++)
            c->recycle.items[j] = c->recycle.items[j + 1];
         ATRIM(c->recycle, c->recycle.count - 1);

         memset(obj, '\0', size);
         obj->kind = class;
         obj->loc = LOC_INVALID;

         return obj;
      }
   }

   return new_object(size, class);
}

static vhpiCharT *new_string(const char *s)
{
   vhpi_context_t *c = vhpi_context();
   if (c->strtab == NULL)
      c->strtab = shash_new(1024);

   vhpiCharT *p = shash_get(c->strtab, s);
   if (p == NULL) {
      const size_t len = strlen(s);
      vhpiCharT *copy = p = pool_malloc(c->pool, len + 1);
      memcpy(copy, s, len + 1);
      shash_put(c->strtab, s, copy);
   }

   return p;
}

__attribute__((format(printf, 1, 2)))
static vhpiCharT *new_stringf(const char *fmt, ...)
{
   va_list ap;
   va_start(ap, fmt);
   char *LOCAL buf = xvasprintf(fmt, ap);
   va_end(ap);

   return new_string(buf);
}

static vhpiCharT *new_upper_string(const char *s)
{
   char *copy LOCAL = xstrdup(s);
   for (char *p = copy; *p; p++)
      *p = toupper_iso88591(*p);

   return new_string(copy);
}

static void vhpi_list_reserve(vhpiObjectListT *list, unsigned num)
{
   if (list->limit >= num)
      return;

   assert(list->count == 0);
   assert(list->items == NULL);

   mem_pool_t *mp = vhpi_context()->pool;

   list->limit = num;
   list->items = pool_malloc_array(mp, num, sizeof(c_vhpiObject *));
}

static inline void vhpi_list_add(vhpiObjectListT *list, c_vhpiObject *obj)
{
   assert(list->count < list->limit);
   list->items[list->count++] = obj;
}

static void init_abstractRegion(c_abstractRegion *r, c_abstractRegion *upper,
                                tree_t t)
{
   const loc_t *loc = tree_loc(t);
   r->object.loc = *loc;

   r->UpperRegion = upper;
   r->LineNo      = loc->first_line;
   r->LineOffset  = loc->line_delta;

   r->tree   = t;
   r->handle = JIT_HANDLE_INVALID;
}

static void init_designInstUnit(c_designInstUnit *iu, c_abstractRegion *upper,
                                tree_t t, c_designUnit *u)
{
   init_abstractRegion(&(iu->region), upper, t);

   iu->DesignUnit = u;
}

static void init_abstractDecl(c_abstractDecl *d, tree_t t, c_abstractRegion *r)
{
   const loc_t *loc = tree_loc(t);
   d->object.loc = *loc;

   d->LineNo     = loc->first_line;
   d->LineOffset = loc->line_delta;
   d->ImmRegion  = r;

   d->type = tree_type(t);
   d->tree = t;
}

static void init_objDecl(c_objDecl *d, tree_t t, c_abstractRegion *ImmRegion)
{
   init_abstractDecl(&(d->decl), t, ImmRegion);

   d->Type = cached_typeDecl(tree_type(t), &(d->decl.object));

   if (d->Type->IsUnconstrained) {
      void *ptr = vhpi_get_value_ptr(&(d->decl.object));
      if (ptr != NULL) {
         vhpiClassKindT kind = vhpi_get_prefix_kind(&(d->decl.object));
         d->Type = build_dynamicSubtype(d->Type, ptr, kind, ImmRegion);
      }
   }

   tree_flags_t flags = tree_flags(t);
   if (flags & TREE_F_LOCALLY_STATIC)
      d->Staticness = vhpiLocallyStatic;
   else if (flags & TREE_F_GLOBALLY_STATIC)
      d->Staticness = vhpiGloballyStatic;
   else
      d->Staticness = vhpiDynamic;

   d->SelectedNames.fn = vhpi_lazy_selected_names;
   d->IndexedNames.fn = vhpi_lazy_indexed_names;
}

static void init_interfaceDecl(c_interfaceDecl *d, tree_t t,
                               int Position, c_abstractRegion *ImmRegion)
{
   init_objDecl(&(d->objDecl), t, ImmRegion);
   d->Position = Position;
}

static void init_subpDecl(c_subpDecl *d, tree_t t)
{
   d->object.loc = *tree_loc(t);
   d->tree = t;
}

static void init_elemDecl(c_elemDecl *ed, tree_t t, c_typeDecl *Type,
                          c_abstractDecl *parent)
{
   init_abstractDecl(&(ed->decl), t, parent->ImmRegion);
   ed->Type = Type;
   ed->Position = tree_pos(t);
   ed->parent = parent;
}

static void init_typeDecl(c_typeDecl *d, tree_t t, type_t type,
                          c_abstractRegion *ImmRegion)
{
   init_abstractDecl(&(d->decl), t, ImmRegion);

   char *full LOCAL = xasprintf("@%s", istr(type_ident(type)));
   char *pos = full, *lastpos;
   while (lastpos = pos, (pos = strchr(pos, '.')))
      *pos = ':';
   d->decl.FullCaseName = new_string(full);

   // Kludge to set the name correctly for nested arrays
   d->decl.CaseName = (vhpiStringT)d->decl.FullCaseName + (lastpos - full) + 1;

   d->type   = type;
   d->format = vhpi_format_for_type(d->type, &d->map_str);
   d->IsUnconstrained = type_is_unconstrained(d->type);
   d->homogeneous = type_is_homogeneous(d->type);
   d->numElems = d->IsUnconstrained ? -1 : 1;
}

static void init_scalarTypeDecl(c_scalarTypeDecl *d, tree_t t, type_t type,
                                c_abstractRegion *ImmRegion)
{
   init_typeDecl(&(d->typeDecl), t, type, ImmRegion);
   d->typeDecl.IsScalar = true;
   d->typeDecl.size = type_bit_width(type) / 8;
}

static void init_compositeTypeDecl(c_compositeTypeDecl *d, tree_t t,
                                   type_t type, c_abstractRegion *ImmRegion)
{
   init_typeDecl(&(d->typeDecl), t, type, ImmRegion);
   d->typeDecl.IsComposite = true;
}

static void init_enumLiteral(c_enumLiteral *el, tree_t t, c_enumTypeDecl *Type)
{
   init_abstractDecl(&(el->decl), t, NULL);
   el->Type = Type;
   el->Position = tree_pos(t);
}

static void init_range(c_range *r, vhpiBooleanT IsUp, vhpiBooleanT IsNull,
                       vhpiBooleanT IsDiscrete)
{
   r->IsUp = IsUp;
   r->IsNull = IsNull;
   r->IsDiscrete = IsDiscrete;
   r->LeftExpr = NULL;
   r->RightExpr = NULL;
}

static void init_expr(c_expr *e, vhpiStaticnessT Staticness, c_typeDecl *Type)
{
   e->Type = Type;
   e->Staticness = Staticness;
}

static void init_stmt(c_stmt *s, tree_t t)
{
   s->IsSeqStmt = false;
   s->LabelName = new_string(istr(tree_ident(t)));
}

static void init_name(c_name *n, vhpiStaticnessT Staticness, c_typeDecl *Type,
                      vhpiStringT Name, vhpiStringT FullName)
{
   init_expr(&(n->expr), Staticness, Type);
   n->CaseName = Name;
   n->FullCaseName = FullName;
   n->SelectedNames.fn = vhpi_lazy_selected_names;
   n->IndexedNames.fn = vhpi_lazy_indexed_names;
}

static void init_prefixedName(c_prefixedName *pn, c_typeDecl *Type,
                              c_vhpiObject *prefix, const char *suffix)
{
   vhpiStringT Name = NULL, FullName = NULL;
   vhpiStaticnessT Staticness = vhpiDynamic;

   c_name *name = is_name(prefix);
   if (name != NULL) {
      Name = new_stringf("%s%s", name->Name, suffix);
      FullName = new_stringf("%s%s", name->FullName, suffix);
   }

   c_objDecl *obj = is_objDecl(prefix);
   if (obj != NULL) {
      Name = new_stringf("%s%s", vhpi_get_case_name(prefix), suffix);
      FullName = new_stringf("%s%s", vhpi_get_full_case_name(prefix), suffix);
      Staticness = obj->Staticness;
   }

   init_name(&(pn->name), Staticness, Type, Name, FullName);
   pn->Prefix = prefix;
}

static void init_indexedName(c_indexedName *in, c_typeDecl *Type,
                             c_vhpiObject *prefix, vhpiObjectListT *Constraints,
                             vhpiIntT indices[])
{
   vhpiIntT BaseIndex = 0;

   LOCAL_TEXT_BUF suffix = tb_new();
   tb_append(suffix, '(');
   for (int i = 0; i < Constraints->count; i++) {
      if (i != 0)
         tb_append(suffix, ',');

      c_intRange *ir = is_intRange(Constraints->items[i]);
      assert(ir != NULL);

      int idx;
      if (ir->LeftBound > ir->RightBound) {
         idx = ir->LeftBound - indices[i];
         BaseIndex *= ir->LeftBound - ir->RightBound + 1;
      }
      else {
         idx = indices[i] - ir->LeftBound;
         BaseIndex *= ir->RightBound - ir->LeftBound + 1;
      }

      BaseIndex += indices[i];
      tb_printf(suffix, "%d", idx);
   }
   tb_append(suffix, ')');

   init_prefixedName(&(in->prefixedName), Type, prefix, tb_get(suffix));
   in->BaseIndex = BaseIndex;

   in->offset = BaseIndex * Type->numElems;
   if (prefix) {
      c_indexedName *pin = is_indexedName(prefix);
      if (pin)
         in->offset += pin->offset;
   }
}

static vhpiIntT range_len(c_intRange *ir)
{
   if (ir->range.IsUp)
      return MAX(ir->RightBound - ir->LeftBound + 1, 0);
   else
      return MAX(ir->LeftBound - ir->RightBound + 1, 0);
}

static void init_selectedName(c_selectedName *sn, c_vhpiObject *prefix,
                              c_elemDecl *Suffix)
{
   assert(prefix != NULL);

   LOCAL_TEXT_BUF suffix = tb_new();
   tb_append(suffix, '.');
   tb_cat(suffix, (const char *)vhpi_get_case_name(&Suffix->decl.object));

   init_prefixedName(&(sn->prefixedName), Suffix->Type, prefix, tb_get(suffix));
   sn->Suffix = Suffix;
}

static void init_designUnit(c_designUnit *u, tree_t t)
{
   init_abstractRegion(&(u->region), NULL, t);

   ident_t uname = tree_ident(t);
   u->UnitName = new_string(istr(uname));
}

static void init_secondaryUnit(c_secondaryUnit *u, tree_t t, c_designUnit *p)
{
   init_designUnit(&(u->designUnit), t);
   u->PrimaryUnit = p;
}

static void init_entityDecl(c_entityDecl *e, tree_t t)
{
   init_designUnit(&(e->designUnit), t);
}

static void init_packDecl(c_packDecl *p, tree_t t)
{
   init_designUnit(&(p->designUnit), t);
}

static vhpiObjectListT *expand_lazy_list(c_vhpiObject *obj, vhpiLazyListT *lazy)
{
   vhpiLazyFnT fn = lazy->fn;
   if (fn != NULL) {
      lazy->fn = NULL;   // Avoid infinite recursion
      (*fn)(obj);
   }

   return &(lazy->list);
}

static void init_refcounted(c_refcounted *rc)
{
   rc->refcount = 0;  // No handles point to this object
}

static bool init_iterator(c_iterator *it, vhpiOneToManyT type,
                          c_vhpiObject *obj)
{
   init_refcounted(&it->refcounted);

   if (obj == NULL) {
      switch (type) {
      case vhpiPackInsts:
         it->list = &(vhpi_context()->packages);
         return true;
      default:
         return false;
      }
   }

   c_abstractRegion *region = is_abstractRegion(obj);
   if (region != NULL) {
      switch (type) {
      case vhpiDecls:
         it->list = expand_lazy_list(obj, &(region->decls));
         return true;
      case vhpiInternalRegions:
         it->filter = (vhpiFilterT)is_abstractRegion;
         it->list = expand_lazy_list(obj, &(region->stmts));
         return true;
      case vhpiConstDecls:
         it->filter = (vhpiFilterT)is_constDecl;
         it->list = expand_lazy_list(obj, &(region->decls));
         return true;
      case vhpiVarDecls:
         it->filter = (vhpiFilterT)is_varDecl;
         it->list = expand_lazy_list(obj, &(region->decls));
         return true;
      case vhpiSigDecls:
         it->filter = (vhpiFilterT)is_sigDecl;
         it->list = expand_lazy_list(obj, &(region->decls));
         return true;
      case vhpiGenericDecls:
         it->filter = (vhpiFilterT)is_genericDecl;
         it->list = expand_lazy_list(obj, &(region->decls));
         return true;
      case vhpiPortDecls:
         it->filter = (vhpiFilterT)is_portDecl;
         it->list = expand_lazy_list(obj, &(region->decls));
         return true;
      case vhpiStmts:
         it->list = expand_lazy_list(obj, &(region->stmts));
         return true;
      case vhpiBlockStmts:
         it->filter = (vhpiFilterT)is_blockStmt;
         it->list = expand_lazy_list(obj, &(region->stmts));
         return true;
      case vhpiCompInstStmts:
         it->filter = (vhpiFilterT)is_compInstStmt;
         it->list = expand_lazy_list(obj, &(region->stmts));
         return true;
      default:
         return false;
      }
   }

   c_subpDecl *subp = is_subpDecl(obj);
   if (subp != NULL) {
      switch (type) {
      case vhpiParamDecls:
         it->list = &(subp->Params);
         return true;
      default:
         return false;
      }
   }

   c_arrayTypeDecl *array = is_arrayTypeDecl(obj);
   if (array != NULL) {
      if (type == vhpiConstraints) {
         it->list = &(array->Constraints);
         return true;
      }
      return false;
   }

   c_enumTypeDecl *etd = is_enumTypeDecl(obj);
   if (etd != NULL) {
      if (type == vhpiEnumLiterals) {
         it->list = expand_lazy_list(obj, &(etd->EnumLiterals));
         return true;
      }
      return false;
   }

   c_recordTypeDecl *record = is_recordTypeDecl(obj);
   if (record != NULL) {
      if (type == vhpiRecordElems) {
         it->list = expand_lazy_list(obj, &(record->RecordElems));
         return true;
      }
      return false;
   }

   c_subTypeDecl *subtype = is_subTypeDecl(obj);
   if (subtype != NULL) {
      if (type == vhpiConstraints) {
         it->list = &(subtype->Constraints);
         return true;
      }
      return false;
   }

   c_physTypeDecl *ptd = is_physTypeDecl(obj);
   if (ptd != NULL) {
      if (type == vhpiConstraints) {
         it->single = &(ptd->constraint->object);
         return true;
      }
      return false;
   }

   c_intTypeDecl *itd = is_intTypeDecl(obj);
   if (itd != NULL) {
      if (type == vhpiConstraints) {
         it->single = &(itd->constraint->object);
         return true;
      }
      return false;
   }

   c_objDecl *od = is_objDecl(obj);
   if (od != NULL) {
      switch(type) {
      case vhpiIndexedNames:
         it->list = expand_lazy_list(obj, &(od->IndexedNames));
         return true;
      case vhpiSelectedNames:
         it->list = expand_lazy_list(obj, &(od->SelectedNames));
         return true;
      default:
         return false;
      }
   }

   c_name *n = is_name(obj);
   if (n != NULL) {
      switch (type) {
      case vhpiIndexedNames:
         it->list = expand_lazy_list(obj, &(n->IndexedNames));
         return true;
      case vhpiSelectedNames:
         it->list = expand_lazy_list(obj, &(n->SelectedNames));
         return true;
      default:
         return false;
      }
   }

   c_tool *t = is_tool(obj);
   if (t != NULL) {
      if (type == vhpiArgvs) {
         it->list = &(t->argv);
         return true;
      }
      return false;
   }

   return false;
}

static void init_callback(c_callback *cb, const vhpiCbDataT *data, int flags)
{
   init_refcounted(&cb->refcounted);

   cb->Reason = data->reason;
   cb->State  = (flags & vhpiDisableCb) ? vhpiDisable : vhpiEnable;
   cb->data   = *data;
}

static void vhpi_signal_event_cb(uint64_t now, rt_signal_t *signal,
                                 rt_watch_t *watch, void *user)
{
   c_vhpiObject *obj = from_handle(user);
   if (obj == NULL)
      return;

   c_callback *cb = is_callback(obj);
   if (cb == NULL)
      return;

   if (cb->State != vhpiEnable)
      return;

   vhpiTimeT time;
   if (cb->data.time != NULL) {
      vhpi_get_time(&time, NULL);
      cb->data.time = &time;
   }

   (cb->data.cb_rtn)(&(cb->data));
}

static void vhpi_global_cb(rt_model_t *m, void *user)
{
   vhpiHandleT handle = user;
   vhpi_context_t *c = vhpi_context();

  {
     handle_slot_t *slot = decode_handle(c, handle);
     if (slot == NULL)
        return;

     c_callback *cb = is_callback(slot->obj);
     if (cb == NULL)
        return;

     assert(cb->State != vhpiMature);

     if (cb->State == vhpiEnable)
        (cb->data.cb_rtn)(&(cb->data));
   }

   // The handle may be invalidated by the user call

   {
      handle_slot_t *slot = decode_handle(c, handle);
      if (slot == NULL)
         return;

      c_callback *cb = is_callback(slot->obj);
      assert(cb != NULL);

      switch (cb->Reason) {
      case vhpiCbRepEndOfProcesses:
      case vhpiCbRepLastKnownDeltaCycle:
      case vhpiCbRepNextTimeStep:
      case vhpiCbRepEndOfTimeStep:
      case vhpiCbRepStartOfNextCycle:
      case vhpiCbValueChange:
         break;    // Repetitive

      default:
         cb->State = vhpiMature;
         drop_handle(c, handle);
         break;
      }
   }
}

static rt_scope_t *vhpi_get_scope_abstractRegion(c_abstractRegion *region)
{
   if (region->scope)
      return region->scope;

   rt_scope_t *scope = find_scope(vhpi_context()->model, region->tree);
   if (scope == NULL) {
      vhpi_error(vhpiError, &(region->object.loc),
                 "cannot find scope object for %s",
                 vhpi_get_case_name(&region->object));
      return NULL;
   }

   region->scope = scope;
   return scope;
}

static rt_scope_t *vhpi_get_scope_objDecl(c_objDecl *decl)
{
   if (decl->scope)
      return decl->scope;

   rt_scope_t *parent = vhpi_get_scope_abstractRegion(decl->decl.ImmRegion);
   if (parent == NULL)
      return NULL;

   decl->scope = child_scope(parent, decl->decl.tree);
   if (decl->scope == NULL)
      vhpi_error(vhpiError, &(decl->decl.object.loc),
                 "cannot find scope object for %s", decl->decl.Name);

   return decl->scope;
}

static rt_scope_t *vhpi_get_scope_prefixedName(c_prefixedName *pn)
{
   if (pn->scope)
      return pn->scope;

   rt_scope_t *parent = NULL;

   c_prefixedName *ppn = is_prefixedName(pn->Prefix);
   if (ppn != NULL)
      parent = vhpi_get_scope_prefixedName(ppn);

   c_objDecl *od = is_objDecl(pn->Prefix);
   if (od != NULL)
      parent = vhpi_get_scope_objDecl(od);

   if (parent == NULL)
      return NULL;

   c_vhpiObject *obj = &(pn->name.expr.object);
   c_indexedName *in = is_indexedName(obj);
   c_selectedName *sn = is_selectedName(obj);
   if (in != NULL)
      pn->scope = child_scope_at(parent, in->BaseIndex);
   else if (sn != NULL)
      pn->scope = child_scope(parent, sn->Suffix->decl.tree);
   else
      fatal_trace("class kind %s not supported in %s",
                  vhpi_class_str(obj->kind), __func__);

   if (pn->scope == NULL)
      vhpi_error(vhpiError, &(obj->loc), "cannot find scope object for %s",
                 pn->name.Name);
   return pn->scope;
}

static rt_signal_t *vhpi_get_signal_objDecl(c_objDecl *decl)
{
   if (decl->signal != NULL)
      return decl->signal;

   rt_scope_t *scope = vhpi_get_scope_abstractRegion(decl->decl.ImmRegion);
   if (scope == NULL)
      return NULL;

   rt_signal_t *signal = find_signal(scope, decl->decl.tree);
   if (signal == NULL) {
      vhpi_error(vhpiError, &(decl->decl.object.loc),
                 "cannot find signal object for %s",
                 vhpi_get_case_name(&decl->decl.object));
      return NULL;
   }

   decl->signal = signal;
   return signal;
}

static rt_signal_t *vhpi_get_signal_prefixedName(c_prefixedName *pn)
{
   if (pn->signal)
      return pn->signal;

   rt_scope_t *scope = NULL;

   c_prefixedName *ppn = is_prefixedName(pn->Prefix);
   if (ppn != NULL) {
      if (ppn->name.expr.Type->homogeneous)
         pn->signal = vhpi_get_signal_prefixedName(ppn);
      else
         scope = vhpi_get_scope_prefixedName(ppn);
   }

   c_objDecl *od = is_objDecl(pn->Prefix);
   if (od != NULL) {
      if (od->Type->homogeneous)
         pn->signal = vhpi_get_signal_objDecl(od);
      else
         scope = vhpi_get_scope_objDecl(od);
   }

   c_vhpiObject *obj = &(pn->name.expr.object);
   if (scope) {
      c_selectedName *sn = is_selectedName(obj);
      assert(sn != NULL);

      pn->signal = find_signal(scope, sn->Suffix->decl.tree);
   }

   if (pn->signal == NULL)
      vhpi_error(vhpiError, &(obj->loc), "cannot find signal object for %s",
                 pn->name.Name);
   return pn->signal;
}

static vhpiClassKindT vhpi_get_prefix_kind(c_vhpiObject *obj)
{
   c_prefixedName *pn = is_prefixedName(obj);
   if (pn != NULL)
      return vhpi_get_prefix_kind(pn->Prefix);

   c_elemDecl *ed = is_elemDecl(obj);
   if (ed != NULL)
      return vhpi_get_prefix_kind(&ed->parent->object);

   return obj->kind;
}

static void *vhpi_get_var(c_abstractRegion *r, ident_t id)
{
   jit_t *j = vhpi_context()->jit;

   if (r->handle == JIT_HANDLE_INVALID) {
      c_packInst *pi = is_packInst(&(r->object));
      if (pi != NULL) {
         ident_t qual = tree_ident(r->tree);
         if (pi->designInstUnit.region.UpperRegion != NULL) {
            for (c_abstractRegion *it = pi->designInstUnit.region.UpperRegion;
                 it != NULL; it = it->UpperRegion)
               qual = ident_prefix(tree_ident(it->tree), qual, '.');

            qual = ident_prefix(lib_name(lib_work()), qual, '.');
         }

         r->handle = jit_lazy_compile(j, qual);

         if (jit_link(j, r->handle) == NULL) {
            vhpi_error(vhpiError, &(r->object.loc), "failed to link package");
            return NULL;
         }
      }
      else {
         rt_scope_t *scope = vhpi_get_scope_abstractRegion(r);

         if (*mptr_get(scope->privdata) == NULL) {
            vhpi_error(vhpiError, &(r->object.loc),
                       "%s has not been elaborated", r->FullName);
            return NULL;
         }

         r->handle = jit_lazy_compile(j, scope->name);
      }
   }

   return jit_get_frame_var(j, r->handle, id);
}

static const jit_layout_t *vhpi_get_layout(c_vhpiObject *obj)
{
   type_t type = NULL;

   c_objDecl *od = is_objDecl(obj);
   if (od != NULL)
      type = od->decl.type;

   c_typeDecl *td = is_typeDecl(obj);
   if (td != NULL)
      type = td->type;

   c_expr *expr = is_expr(obj);
   if (expr != NULL)
      type = expr->Type->type;

   if (type == NULL)
      return NULL;

   switch (vhpi_get_prefix_kind(obj)) {
   case vhpiPortDeclK:
   case vhpiSigDeclK:
      return signal_layout_of(type);
   default:
      return layout_of(type);
   }
}

static void *vhpi_get_value_ptr(c_vhpiObject *obj)
{
   c_prefixedName *pn = is_prefixedName(obj);
   if (pn != NULL) {
      void *base = vhpi_get_value_ptr(pn->Prefix);
      if (base == NULL)
         return NULL;

      const jit_layout_t *l = vhpi_get_layout(pn->Prefix);
      if (l == NULL)
         return NULL;

      c_selectedName *sn = is_selectedName(obj);
      if (sn != NULL) {
         assert(sn->Suffix->Position < l->nparts);
         return base + l->parts[sn->Suffix->Position].offset;
      }

      c_indexedName *in = is_indexedName(obj);
      if (in != NULL) {
         if (l->parts[0].class == LC_EXTERNAL)
            return ((ffi_uarray_t *)base)->ptr;   // Wrapped array
         else
            return base;
      }

      vhpi_error(vhpiInternal, &(obj->loc), "unsupported prefixed name kind %s",
                 vhpi_class_str(obj->kind));
      return NULL;
   }

   c_compositeTypeDecl *ctd = is_compositeTypeDecl(obj);
   if (ctd != NULL) {
      void *base = vhpi_get_var(ctd->typeDecl.decl.ImmRegion,
                                type_ident(ctd->typeDecl.type));

      if (base == NULL)
         vhpi_error(vhpiInternal, &(obj->loc), "missing bounds variable for %s",
                    type_pp(ctd->typeDecl.type));

      return base;
   }

   c_elemDecl *ed = is_elemDecl(obj);
   if (ed != NULL) {
      c_vhpiObject *pobj = &(ed->parent->object);
      void *base = vhpi_get_value_ptr(pobj);
      if (base == NULL)
         return NULL;

      const jit_layout_t *l = vhpi_get_layout(pobj);
      assert(l != NULL);
      assert(ed->Position < l->nparts);

      return base + l->parts[ed->Position].offset;
   }

   c_objDecl *decl = is_objDecl(obj);
   assert(decl != NULL);

   if (decl->decl.ImmRegion == NULL)
      return NULL;

   return vhpi_get_var(decl->decl.ImmRegion, tree_ident(decl->decl.tree));
}

static void vhpi_get_uarray(c_vhpiObject *obj, void **ptr, ffi_dim_t **dims)
{
   if (ptr) *ptr = NULL;
   if (dims) *dims = NULL;

   void *base = vhpi_get_value_ptr(obj);
   if (base == NULL)
      return;

   if (ptr != NULL)
      *ptr = *(void **)base;

   if (dims != NULL) {
      switch (vhpi_get_prefix_kind(obj)) {
      case vhpiSigDeclK:
      case vhpiPortDeclK:
         // Signals have extra word for offset
         *dims = base + 2*sizeof(int64_t);
         break;
      default:
         *dims = base + sizeof(int64_t);
         break;
      }
   }
}

static int vhpi_count_subsignals(rt_model_t *m, rt_scope_t *s)
{
   assert(is_signal_scope(s));

   int count = s->signals.count;
   for (int i = 0; i < s->children.count; i++)
      count += vhpi_count_subsignals(m, s->children.items[i]);

   return count;
}

static void vhpi_watch_scope(rt_model_t *m, rt_scope_t *s, rt_watch_t *w)
{
   assert(is_signal_scope(s));

   for (int i = 0; i < s->signals.count; i++)
      model_set_event_cb(m, s->signals.items[i], w);

   for (int i = 0; i < s->children.count; i++)
      vhpi_watch_scope(m, s->children.items[i], w);
}

static vhpiStringT vhpi_get_case_name(c_vhpiObject *obj)
{
   c_abstractDecl *ad = is_abstractDecl(obj);
   if (ad != NULL && ad->CaseName != NULL)
      return ad->CaseName;
   else if (ad != NULL)
      return (ad->CaseName = new_string(istr(tree_ident(ad->tree))));

   c_name *n = is_name(obj);
   if (n != NULL && n->CaseName != NULL)
      return n->CaseName;
   else if (n != NULL)
      should_not_reach_here();

   c_abstractRegion *r = is_abstractRegion(obj);
   if (r != NULL && r->CaseName != NULL)
      return r->CaseName;
   else if (r != NULL) {
      const char *qual = istr(tree_ident(r->tree));
      if (is_design_unit(r->tree))
         return (r->CaseName = new_string(strrchr(qual, '.') + 1));
      else
         return (r->CaseName = new_string(qual));
   }

   return NULL;
}

static vhpiStringT vhpi_get_name(c_vhpiObject *obj)
{
   c_abstractDecl *ad = is_abstractDecl(obj);
   if (ad != NULL && ad->Name != NULL)
      return ad->Name;
   else if (ad != NULL)
      return (ad->Name = new_upper_string((char *)vhpi_get_case_name(obj)));

   c_name *n = is_name(obj);
   if (n != NULL && n->Name != NULL)
      return n->Name;
   else if (n != NULL)
      return (n->Name = new_upper_string((char *)vhpi_get_case_name(obj)));

   c_abstractRegion *r = is_abstractRegion(obj);
   if (r != NULL && r->Name != NULL)
      return r->Name;
   else if (r != NULL)
      return (r->Name = new_upper_string((char *)vhpi_get_case_name(obj)));

   c_tool *t = is_tool(obj);
   if (t != NULL)
      return (vhpiStringT)PACKAGE_NAME;

   return NULL;
}

static vhpiStringT vhpi_get_full_case_name(c_vhpiObject *obj)
{
   c_abstractDecl *ad = is_abstractDecl(obj);
   if (ad != NULL && ad->FullCaseName != NULL)
      return ad->FullCaseName;
   else if (ad != NULL && ad->ImmRegion != NULL) {
      vhpiStringT prefix = vhpi_get_full_case_name(&ad->ImmRegion->object);
      const char *suffix = istr(tree_ident(ad->tree));
      return (ad->FullCaseName = new_stringf("%s:%s", prefix, suffix));
   }

   c_abstractRegion *r = is_abstractRegion(obj);
   if (r != NULL && r->FullCaseName != NULL)
      return r->FullCaseName;
   else if (r != NULL) {
      const char *suffix = istr(tree_ident(r->tree));
      if (is_design_unit(r->tree))
         return (r->FullCaseName = new_stringf("@%s", suffix));
      else
         return (r->FullCaseName = new_stringf(":%s", suffix));
   }

   c_name *n = is_name(obj);
   if (n != NULL && n->FullCaseName != NULL)
      return n->FullCaseName;
   else if (n != NULL)
      should_not_reach_here();

   should_not_reach_here();
}

static vhpiStringT vhpi_get_full_name(c_vhpiObject *obj)
{
   c_abstractDecl *ad = is_abstractDecl(obj);
   if (ad != NULL && ad->FullName != NULL)
      return ad->FullName;
   else if (ad != NULL) {
      vhpiStringT fcn = vhpi_get_full_case_name(obj);
      return (ad->FullName = new_upper_string((char *)fcn));
   }

   c_name *n = is_name(obj);
   if (n != NULL && n->FullName != NULL)
      return n->FullName;
   else if (n != NULL) {
      vhpiStringT fcn = vhpi_get_full_case_name(obj);
      return (n->FullName = new_upper_string((char *)fcn));
   }

   c_abstractRegion *r = is_abstractRegion(obj);
   if (r != NULL && r->FullName != NULL)
      return r->FullName;
   else if (r != NULL) {
      vhpiStringT fcn = vhpi_get_full_case_name(obj);
      return (r->Name = new_upper_string((char *)fcn));
   }

   should_not_reach_here();
}

static bool vhpi_name_cmp(c_vhpiObject *obj, const char *str)
{
   return strcasecmp((char *)vhpi_get_case_name(obj), str) == 0;
}

////////////////////////////////////////////////////////////////////////////////
// Public API

DLLEXPORT
int vhpi_release_handle(vhpiHandleT handle)
{
   vhpi_clear_error();

   VHPI_TRACE("handle=%s", handle_pp(handle));

   vhpi_context_t *c = vhpi_context();
   handle_slot_t *slot = decode_handle(c, handle);
   if (slot == NULL) {
      vhpi_error(vhpiError, NULL, "invalid handle %p", handle);
      return 1;
   }
   else if (slot->kind == HANDLE_INTERNAL) {
      vhpi_error(vhpiError, &(slot->obj->loc), "cannot release this handle as "
                 "it is owned by the system");
      return 1;
   }

   drop_handle(c, handle);
   return 0;
}

DLLEXPORT
int vhpi_compare_handles(vhpiHandleT handle1, vhpiHandleT handle2)
{
   vhpi_clear_error();

   VHPI_TRACE("vhpi_compare_handles handle1=%p handle2=%p", handle1, handle2);

   if (handle1 == handle2)
      return true;

   vhpi_context_t *c = vhpi_context();
   handle_slot_t *slot1 = decode_handle(c, handle1);
   handle_slot_t *slot2 = decode_handle(c, handle2);

   return slot1 != NULL && slot2 != NULL && slot1->obj == slot2->obj;
}

DLLEXPORT
vhpiHandleT vhpi_register_cb(vhpiCbDataT *cb_data_p, int32_t flags)
{
   vhpi_clear_error();

   VHPI_TRACE("cb_datap_p=%s flags=%x", cb_data_pp(cb_data_p), flags);

   rt_model_t *m = vhpi_context()->model;

   switch (cb_data_p->reason) {
   case vhpiCbStartOfSimulation:
   case vhpiCbEndOfSimulation:
   case vhpiCbStartOfInitialization:
   case vhpiCbEndOfInitialization:
   case vhpiCbNextTimeStep:
   case vhpiCbRepNextTimeStep:
   case vhpiCbStartOfNextCycle:
   case vhpiCbRepStartOfNextCycle:
   case vhpiCbEndOfTimeStep:
   case vhpiCbRepEndOfTimeStep:
   case vhpiCbEndOfProcesses:
   case vhpiCbRepEndOfProcesses:
   case vhpiCbLastKnownDeltaCycle:
   case vhpiCbRepLastKnownDeltaCycle:
      {
         c_callback *cb = recyle_object(sizeof(c_callback), vhpiCallbackK);
         init_callback(cb, cb_data_p, flags);

         if (cb->data.obj != NULL) {
            vhpi_error(vhpiWarning, NULL, "ignoring non-NULL obj field for %s",
                       vhpi_cb_reason_str(cb_data_p->reason));
            cb->data.obj = NULL;
         }

         if (cb->data.time != NULL) {
            vhpi_error(vhpiWarning, NULL, "ignoring non-NULL time field for %s",
                       vhpi_cb_reason_str(cb_data_p->reason));
            cb->data.time = NULL;
         }

         if (cb->data.value != NULL) {
            vhpi_error(vhpiWarning, NULL, "ignoring non-NULL value field for "
                       "%s", vhpi_cb_reason_str(cb_data_p->reason));
            cb->data.value = NULL;
         }

         cb->handle = internal_handle_for(&(cb->refcounted.object));
         APUSH(vhpi_context()->callbacks, cb->handle);

         if (flags & vhpiReturnCb)
            return user_handle_for(&(cb->refcounted.object));
         else
            return NULL;
      }

   case vhpiCbAfterDelay:
      {
         if (cb_data_p->time == NULL) {
            vhpi_error(vhpiError, NULL, "missing time for vhpiCbAfterDelay");
            return NULL;
         }

         c_callback *cb = recyle_object(sizeof(c_callback), vhpiCallbackK);
         init_callback(cb, cb_data_p, flags);

         const uint64_t now = model_now(m, NULL);
         const uint64_t when = vhpi_time_to_native(cb_data_p->time) + now;

         cb->handle = internal_handle_for(&(cb->refcounted.object));
         model_set_timeout_cb(m, when, vhpi_global_cb, cb->handle);

         if (flags & vhpiReturnCb)
            return user_handle_for(&(cb->refcounted.object));
         else
            return NULL;
      }

   case vhpiCbValueChange:
      {
         c_vhpiObject *obj = from_handle(cb_data_p->obj);
         if (obj == NULL)
            return NULL;

         rt_signal_t *signal = NULL;
         rt_scope_t *scope = NULL;

         c_prefixedName *pn;
         c_objDecl *decl;
         if ((pn = is_prefixedName(obj))) {
            if ((signal = vhpi_get_signal_prefixedName(pn)) == NULL)
               return NULL;
         }
         else if ((decl = is_objDecl(obj))) {
            if (decl->Type->homogeneous) {
               if ((signal = vhpi_get_signal_objDecl(decl)) == NULL)
                  return NULL;
            }
            else if ((scope = vhpi_get_scope_objDecl(decl)) == NULL)
               return NULL;
         }
         else {
            vhpi_error(vhpiInternal, &(obj->loc), "cannot register value "
                       "callback for kind %s", vhpi_class_str(obj->kind));
            return NULL;
         }

         c_callback *cb = recyle_object(sizeof(c_callback), vhpiCallbackK);
         init_callback(cb, cb_data_p, flags);

         // LRM 08 section 23.29: [..] if the obj member of the callback
         // data structure contains a handle, the VHPI program may
         // release the handle after the vhpi_register_cb function
         // returns without affecting registration of the callback.
         cb->data.obj = internal_handle_for(obj);

         const int slots = scope != NULL ? vhpi_count_subsignals(m, scope) : 1;

         cb->handle = internal_handle_for(&(cb->refcounted.object));
         cb->watch = watch_new(m, vhpi_signal_event_cb, cb->handle,
                               WATCH_EVENT, slots);

         if (signal != NULL)
            cb->watch = model_set_event_cb(m, signal, cb->watch);
         else
            vhpi_watch_scope(m, scope, cb->watch);

         if (flags & vhpiReturnCb)
            return user_handle_for(&(cb->refcounted.object));
         else
            return NULL;
      }

   default:
      vhpi_error(vhpiInternal, NULL, "unsupported reason %s",
                 vhpi_cb_reason_str(cb_data_p->reason));
      return NULL;
   }
}

DLLEXPORT
int vhpi_remove_cb(vhpiHandleT handle)
{
   vhpi_clear_error();

   VHPI_TRACE("handle=%s", handle_pp(handle));

   c_vhpiObject *obj = from_handle(handle);
   if (obj == NULL)
      return 1;

   c_callback *cb = cast_callback(obj);
   if (cb == NULL)
      return 1;

   vhpi_context_t *c = vhpi_context();

   if (cb->Reason == vhpiCbValueChange) {
      watch_free(c->model, cb->watch);
      cb->watch = NULL;

      drop_handle(c, cb->data.obj);
   }

   cb->State = vhpiMature;

   drop_handle(c, cb->handle);   // Internal handle
   drop_handle(c, handle);       // User handle
   return 0;
}

DLLEXPORT
int vhpi_disable_cb(vhpiHandleT cb_obj)
{
   vhpi_clear_error();

   VHPI_TRACE("cb_obj=%s", handle_pp(cb_obj));

   c_vhpiObject *obj = from_handle(cb_obj);
   if (obj == NULL)
      return 1;

   c_callback *cb = cast_callback(obj);
   if (cb == NULL)
      return 1;

   if (cb->State != vhpiEnable) {
      vhpi_error(vhpiWarning, &(obj->loc),
                 "callback must be enabled in order to disable it");
      return 1;
   }

   cb->State = vhpiDisable;
   return 0;
}

DLLEXPORT
int vhpi_enable_cb(vhpiHandleT cb_obj)
{
   vhpi_clear_error();

   VHPI_TRACE("cb_obj=%s", handle_pp(cb_obj));

   c_vhpiObject *obj = from_handle(cb_obj);
   if (obj == NULL)
      return 1;

   c_callback *cb = cast_callback(obj);
   if (cb == NULL)
      return 1;

   if (cb->State != vhpiDisable) {
      vhpi_error(vhpiWarning, &(obj->loc),
                 "callback must be disabled in order to enable it");
      return 1;
   }

   cb->State = vhpiEnable;
   return 0;
}

DLLEXPORT
int vhpi_get_cb_info(vhpiHandleT object, vhpiCbDataT *cb_data_p)
{
   vhpi_clear_error();

   VHPI_TRACE("object=%s", handle_pp(object));

   c_vhpiObject *obj = from_handle(object);
   if (obj == NULL)
      return 1;

   c_callback *cb = cast_callback(obj);
   if (cb == NULL)
      return 1;

   *cb_data_p = cb->data;
   return 0;
}

DLLEXPORT
vhpiHandleT vhpi_handle(vhpiOneToOneT type, vhpiHandleT referenceHandle)
{
   vhpi_clear_error();

   VHPI_TRACE("type=%s referenceHandle=%s", vhpi_one_to_one_str(type),
              handle_pp(referenceHandle));

   switch (type) {
   case vhpiRootInst:
      {
         vhpi_context_t *c = vhpi_context();
         c_rootInst *root = c->root;
         if (root == NULL && c->vlog_top != NULL) {
            vhpi_error(vhpiError, tree_loc(c->vlog_top), "the top-level unit "
                       "%s is a Verilog module, which VHPI does not model: "
                       "there is no root instance",
                       istr(tree_ident(c->vlog_top)));
            return NULL;
         }
         else if (root == NULL) {
            vhpi_error(vhpiError, NULL, "cannot get root instance before "
                       "simulation has started");
            return NULL;
         }

         return user_handle_for(&root->designInstUnit.region.object);
      }
   case vhpiTool:
      return user_handle_for(&(vhpi_context()->tool->object));
   default:
      break;
   }

   c_vhpiObject *obj = from_handle(referenceHandle);
   if (obj == NULL)
      return NULL;

   switch (type) {
   case vhpiBaseType:
      {
         c_typeDecl *td = is_typeDecl(obj);
         if (td != NULL) {
            td = td->BaseType ?: td;
            return user_handle_for(&(td->decl.object));
         }

         c_objDecl *od = is_objDecl(obj);
         if (od != NULL) {
            td = od->Type->BaseType ?: od->Type;
            return user_handle_for(&(td->decl.object));
         }

         c_expr *e = is_expr(obj);
         if (e != NULL) {
            td = e->Type->BaseType ?: e->Type;
            return user_handle_for(&(td->decl.object));
         }

         c_enumLiteral *el = is_enumLiteral(obj);
         if (el != NULL) {
            td = el->Type->scalar.typeDecl.BaseType ?:
               &(el->Type->scalar.typeDecl);
            return user_handle_for(&(td->decl.object));
         }

         c_elemDecl *ed = is_elemDecl(obj);
         if (ed != NULL) {
            td = ed->Type->BaseType ?: ed->Type;
            return user_handle_for(&(td->decl.object));
         }
      }
      break;

   case vhpiType:
   case DEPRECATED_vhpiSubtype:
      {
         c_objDecl *od = is_objDecl(obj);
         if (od != NULL)
            return user_handle_for(&(od->Type->decl.object));

         c_elemDecl *ed = is_elemDecl(obj);
         if (ed != NULL)
            return user_handle_for(&(ed->Type->decl.object));

         c_expr *e = is_expr(obj);
         if (e != NULL)
            return user_handle_for(&(e->Type->decl.object));
      }
      break;

   case vhpiElemType:
      {
         c_arrayTypeDecl *a = is_arrayTypeDecl(obj);
         if (a != NULL)
            return user_handle_for(&(a->ElemType->decl.object));
      }
      break;

   case vhpiValType:
      {
         c_accessTypeDecl *atd = is_accessTypeDecl(obj);
         if (atd != NULL && atd->ValType == NULL)
            return NULL;   // Access to incomplete type
         else if (atd != NULL)
            return user_handle_for(&(atd->ValType->decl.object));

         c_fileTypeDecl *ftd = is_fileTypeDecl(obj);
         if (ftd != NULL)
            return user_handle_for(&(ftd->ValType->decl.object));
      }
      break;

   case vhpiDesignUnit:
      {
         c_designInstUnit *iu = cast_designInstUnit(obj);
         if (iu == NULL)
            return NULL;

         if (iu->DesignUnit == NULL)
            return NULL;  // Unbound instance

         return user_handle_for(&(iu->DesignUnit->region.object));
      }

   case vhpiPrimaryUnit:
      {
         c_secondaryUnit *su = cast_secondaryUnit(obj);
         if (su == NULL)
            return NULL;

         return user_handle_for(&(su->PrimaryUnit->region.object));
      }

   case vhpiPrefix:
      {
         c_prefixedName *pn = cast_prefixedName(obj);
         if (pn == NULL)
            return NULL;

         return user_handle_for(pn->Prefix);
      }
   case vhpiSuffix:
      {
         c_selectedName *sn = cast_selectedName(obj);
         if (sn == NULL)
            return NULL;

         return user_handle_for(&(sn->Suffix->decl.object));
      }
   case vhpiParamDecl:
      {
         c_forGenerate *g = cast_forGenerate(obj);
         if (g == NULL)
            return NULL;

         return user_handle_for(&(g->ParamDecl->objDecl.decl.object));
      }
   case DEPRECATED_vhpiReturnTypeMark:
   case DEPRECATED_vhpiName:
   case DEPRECATED_vhpiTypeMark:
   case DEPRECATED_vhpiDecl:
      vhpi_error(vhpiError, &(obj->loc), "relationship %s is deprecated and "
                 "not implemented in vhpi_handle", vhpi_one_to_one_str(type));
      return NULL;
   default:
      vhpi_error(vhpiInternal, &(obj->loc), "relationship %s not supported in "
                 "vhpi_handle", vhpi_one_to_one_str(type));
      return NULL;
   }

   vhpi_error(vhpiError, &(obj->loc), "invalid relationship %s for handle %s",
              vhpi_one_to_one_str(type), handle_pp(referenceHandle));
   return NULL;
}

DLLEXPORT
vhpiHandleT vhpi_handle_by_name(const char *name, vhpiHandleT scope)
{
   vhpi_clear_error();

   VHPI_TRACE("name=%s scope=%p", name, scope);

   char *copy LOCAL = xstrdup(name), *saveptr;
   char *elem = strtok_r(copy, ":.", &saveptr);

   c_vhpiObject *where = NULL;
   if (scope == NULL) {
      vhpi_context_t *c = vhpi_context();

      if (elem == NULL) {
         vhpi_error(vhpiError, NULL, "empty name in vhpi_handle_by_name");
         return NULL;
      }
      else if (c->root != NULL
               && vhpi_name_cmp(&c->root->designInstUnit.region.object, elem))
         where = &(c->root->designInstUnit.region.object);
      else {
         for (int i = 0; i < c->packages.count; i++) {
            if (vhpi_name_cmp(c->packages.items[i], elem)) {
               where = c->packages.items[i];
               break;
            }
         }

         if (where == NULL && c->root == NULL && c->vlog_top != NULL) {
            vhpi_error(vhpiError, tree_loc(c->vlog_top), "no design unit "
                       "instance named %s: the top-level unit %s is a "
                       "Verilog module, which VHPI does not model", elem,
                       istr(tree_ident(c->vlog_top)));
            return NULL;
         }
         else if (where == NULL) {
            vhpi_error(vhpiError, NULL, "no design unit instance named %s",
                       elem);
            return NULL;
         }
      }

      elem = strtok_r(NULL, ":.", &saveptr);
   }
   else if ((where = from_handle(scope)) == NULL)
      return NULL;

   for (; elem != NULL; elem = strtok_r(NULL, ":.", &saveptr)) {
      bool found = false;
      c_iterator it = {};
      c_abstractRegion *region = is_abstractRegion(where);
      if (region != NULL) {
         vhpiObjectListT *decls = expand_lazy_list(where, &(region->decls));
         for (int i = 0; i < decls->count; i++) {
            if (vhpi_name_cmp(decls->items[i], elem)) {
               where = decls->items[i];
               found = true;
               break;
            }
         }

         if (!found) {
            vhpiObjectListT *stmts = expand_lazy_list(where, &(region->stmts));
            for (int i = 0; i < stmts->count; i++) {
               c_abstractRegion *r = is_abstractRegion(stmts->items[i]);
               if (r != NULL && vhpi_name_cmp(stmts->items[i], elem)) {
                  where = &(r->object);
                  found = true;
                  break;
               }
            }
         }
      }
      else if (init_iterator(&it, vhpiSelectedNames, where)) {
         for (int i = 0; i < it.list->count; i++) {
            c_selectedName *sn = is_selectedName(it.list->items[i]);
            assert(sn != NULL);

            if (vhpi_name_cmp(&sn->Suffix->decl.object, elem)) {
               where = &(sn->prefixedName.name.expr.object);
               found = true;
               break;
            }
         }
      }

      if (!found) {
         vhpi_error(vhpiError, &(where->loc), "suffix %s not found in prefix "
                    "of class %s", elem, vhpi_class_str(where->kind));
         return NULL;
      }
   }

   return user_handle_for(where);
}

DLLEXPORT
vhpiHandleT vhpi_handle_by_index(vhpiOneToManyT itRel,
                                 vhpiHandleT parent,
                                 int32_t index)
{
   vhpi_clear_error();

   VHPI_TRACE("itRel=%s parent=%s index=%d", vhpi_one_to_many_str(itRel),
              handle_pp(parent), index);

   c_vhpiObject *obj = NULL;
   if (parent != NULL && (obj = from_handle(parent)) == NULL)
      return NULL;

   c_iterator it = {};
   if (!init_iterator(&it, itRel, obj)) {
      vhpi_error(vhpiError, obj ? &(obj->loc) : NULL,
                 "relation %s not supported for parent %s",
                 vhpi_one_to_many_str(itRel), handle_pp(parent));
      return NULL;
   }

   if (it.single ? index : index >= it.list->count) {
      vhpi_error(vhpiError, obj ? &(obj->loc) : NULL, "invalid %s index %d",
                 vhpi_one_to_many_str(itRel), index);
      return NULL;
   }

   return user_handle_for(it.single ?: it.list->items[index]);
}

DLLEXPORT
vhpiHandleT vhpi_iterator(vhpiOneToManyT type, vhpiHandleT handle)
{
   VHPI_TRACE("type=%s handle=%s", vhpi_one_to_many_str(type),
              handle_pp(handle));

   c_vhpiObject *obj = NULL;
   if (handle != NULL && (obj = from_handle(handle)) == NULL)
      return NULL;

   c_iterator *it = recyle_object(sizeof(c_iterator), vhpiIteratorK);
   if (!init_iterator(it, type, obj)) {
      vhpi_error(vhpiError, obj ? &(obj->loc) : NULL,
                 "relation %s not supported for handle %s",
                 vhpi_one_to_many_str(type), handle_pp(handle));
      return NULL;
   }

   return user_handle_for(&(it->refcounted.object));
}

DLLEXPORT
vhpiHandleT vhpi_scan(vhpiHandleT iterator)
{
   VHPI_TRACE("handle=%s", handle_pp(iterator));

   c_vhpiObject *obj = from_handle(iterator);
   if (obj == NULL)
      return NULL;

   c_iterator *it = cast_iterator(obj);
   if (it == NULL)
      return NULL;

   if (it->single != NULL && it->pos++ > 0)
      goto end_of_iterator;
   else if (it->single != NULL)
      return user_handle_for(it->single);

   while (it->pos < it->list->count) {
      c_vhpiObject *obj = it->list->items[it->pos++];
      if (it->filter == NULL || (*it->filter)(obj) != NULL)
         return user_handle_for(obj);
   }


 end_of_iterator:
   // According to LRM 2008 section 23.33 the handle is released by
   // vhpi_scan when it reaches the end of the list
   drop_handle(vhpi_context(), iterator);

   return NULL;
}

DLLEXPORT
vhpiIntT vhpi_get(vhpiIntPropertyT property, vhpiHandleT handle)
{
   vhpi_clear_error();

   VHPI_TRACE("property=%s handle=%s", vhpi_property_str(property),
              handle_pp(handle));

   c_vhpiObject *obj = from_handle(handle);
   if (obj == NULL)
      return vhpiUndefined;

   switch (property) {
   case vhpiStateP:
      {
         c_callback *cb = cast_callback(obj);
         if (cb == NULL)
            goto missing_property;

         return cb->State;
      }

   case vhpiKindP:
      return obj->kind;

   case vhpiIsCompositeP:
   case vhpiIsScalarP:
      {
         c_typeDecl *td = is_typeDecl(obj);
         if (td == NULL)
            goto missing_property;

         if (property == vhpiIsCompositeP)
            return td->IsComposite;
         else
            return td->IsScalar;
      }

   case vhpiSizeP:
      {
         c_typeDecl *td = NULL;
         c_name *n = is_name(obj);
         if (n != NULL)
            td = n->expr.Type;
         else {
            c_objDecl *decl = is_objDecl(obj);
            if (decl != NULL)
               td = decl->Type;
         }

         if (td == NULL)
            goto missing_property;

         assert(td->numElems >= 0);
         return td->numElems;
      }

   case vhpiArgcP:
      {
         c_tool *t = cast_tool(obj);
         if (t == NULL)
            return vhpiUndefined;
         return t->argv.count;
      }

   case vhpiNumDimensionsP:
      {
         c_arrayTypeDecl *a = is_arrayTypeDecl(obj);
         if (a != NULL)
            return a->NumDimensions;

         c_subTypeDecl *s = is_subTypeDecl(obj);
         if (s != NULL
             && s->typeDecl.BaseType->decl.object.kind == vhpiArrayTypeDeclK)
            return s->Constraints.count;

         goto missing_property;
      }

   case vhpiIsUnconstrainedP:
      {
         c_range *r = is_range(obj);
         if (r != NULL)
            return r->IsUnconstrained;

         c_typeDecl *td = is_typeDecl(obj);
         if (td != NULL)
            return td->IsUnconstrained;

         goto missing_property;
      }

   case vhpiLeftBoundP:
   case vhpiRightBoundP:
      {
         c_intRange *ir = cast_intRange(obj);
         if (ir == NULL)
            goto missing_property;

         if (ir->range.IsUnconstrained) {
            vhpi_error(vhpiError, &(obj->loc), "cannot get bounds of "
                       "unconstrained range");
            return vhpiUndefined;
         }
         else if (property == vhpiLeftBoundP)
            return ir->LeftBound;
         else
            return ir->RightBound;
      }

   case vhpiIsUpP:
   case vhpiIsNullP:
   case vhpiIsDiscreteP:
      {
         c_range *r = is_range(obj);
         if (r == NULL)
            goto missing_property;

         if (property == vhpiIsUpP)
            return r->IsUp;
         else if (property == vhpiIsNullP)
            return r->IsNull;
         else
            return r->IsDiscrete;
      }

   case vhpiStaticnessP:
      {
         c_objDecl *decl = is_objDecl(obj);
         if (decl != NULL)
            return decl->Staticness;

         c_enumLiteral *el = is_enumLiteral(obj);
         if (el != NULL)
            return vhpiGloballyStatic;

         c_expr *e = cast_expr(obj);
         if (e == NULL)
            goto missing_property;

         return e->Staticness;
      }

   case vhpiBaseIndexP:
      {
         c_indexedName *in = cast_indexedName(obj);
         if (in == NULL)
            return vhpiUndefined;

         return in->BaseIndex;
      }

   case vhpiNumLiteralsP:
      {
         c_enumTypeDecl *etd = cast_enumTypeDecl(obj);
         if (etd == NULL)
            goto missing_property;

         return expand_lazy_list(obj, &(etd->EnumLiterals))->count;
      }

   case vhpiPositionP:
      {
         c_elemDecl *ed = is_elemDecl(obj);
         if (ed != NULL)
            return ed->Position;

         c_enumLiteral *el = cast_enumLiteral(obj);
         if (el == NULL)
            goto missing_property;

         return el->Position;
      }

   case vhpiNumFieldsP:
      {
         c_recordTypeDecl *rtd = cast_recordTypeDecl(obj);
         if (rtd == NULL)
            goto missing_property;

         return expand_lazy_list(obj, &rtd->RecordElems)->count;
      }

   case vhpiModeP:
      {
         c_genericDecl *gd = is_genericDecl(obj);
         if (gd != NULL)
            return gd->Mode;

         c_portDecl *pd = is_portDecl(obj);
         if (pd != NULL)
            return pd->Mode;

         goto missing_property;
      }

   case vhpiIsLocalP:
      {
         c_genericDecl *gd = is_genericDecl(obj);
         if (gd == NULL)
            goto missing_property;

         return gd->IsLocal;
      }

   case vhpiIsGuardedP:
      {
         c_blockStmt *bs = is_blockStmt(obj);
         if (bs == NULL)
            goto missing_property;

         return bs->IsGuarded;
      }

   case vhpiIsSeqStmtP:
      {
         c_stmt *s = is_stmt(obj);
         if (s == NULL)
            goto missing_property;

         return s->IsSeqStmt;
      }

   case vhpiGenerateIndexP:
      {
         c_forGenerate *g = is_forGenerate(obj);
         if (g == NULL)
            goto missing_property;

         return g->GenerateIndex;
      }

   default:
      vhpi_error(vhpiFailure, &(obj->loc), "unsupported property %s in "
                 "vhpi_get", vhpi_property_str(property));
      return vhpiUndefined;
   }

missing_property:
   vhpi_error(vhpiError, &(obj->loc), "object does not have property %s",
              vhpi_property_str(property));
   return vhpiUndefined;
}

DLLEXPORT
const vhpiCharT *vhpi_get_str(vhpiStrPropertyT property, vhpiHandleT handle)
{
   vhpi_clear_error();

   VHPI_TRACE("property=%s handle=%s", vhpi_property_str(property),
              handle_pp(handle));

   c_vhpiObject *obj = from_handle(handle);
   if (obj == NULL)
      return NULL;

   switch (property) {
   case vhpiKindStrP:
      return (vhpiCharT *)vhpi_class_str(obj->kind);

   case vhpiNameP:
      {
         vhpiStringT str = vhpi_get_name(obj);
         if (str != NULL)
            return str;

         goto missing_property;
      }

   case vhpiCaseNameP:
      {
         vhpiStringT str = vhpi_get_case_name(obj);
         if (str != NULL)
            return str;

         goto missing_property;
      }

   case vhpiFullNameP:
      {
         vhpiStringT str = vhpi_get_full_name(obj);
         if (str != NULL)
            return str;

         goto missing_property;
      }

   case vhpiFullCaseNameP:
      {
         vhpiStringT str = vhpi_get_full_case_name(obj);
         if (str != NULL)
            return str;

         goto missing_property;
      }

   case vhpiToolVersionP:
      {
         c_tool *t = is_tool(obj);
         if (t != NULL)
            return (vhpiCharT *)PACKAGE_VERSION;

         goto missing_property;
      }

   case vhpiUnitNameP:
      {
         c_designUnit *du = is_designUnit(obj);
         if (du != NULL)
            return du->UnitName;

         goto missing_property;
      }

   case vhpiStrValP:
      {
         c_argv *arg = is_argv(obj);
         if (arg != NULL)
            return arg->StrVal;

         c_enumLiteral *el = is_enumLiteral(obj);
         if (el != NULL)
            return vhpi_get_name(obj);

         goto missing_property;
      }

   case vhpiLabelNameP:
      {
         c_stmt *s = is_stmt(obj);
         if (s != NULL)
            return s->LabelName;

         goto missing_property;
      }

   case vhpiFileNameP:
      {
         c_abstractRegion *region = is_abstractRegion(obj);
         if (region != NULL)
            return (vhpiCharT *)loc_file_str(&(region->object.loc));

         c_abstractDecl *d = is_abstractDecl(obj);
         if (d != NULL)
            return (vhpiCharT *)loc_file_str(&(d->object.loc));

         goto missing_property;
      }

   default:
      vhpi_error(vhpiFailure, &(obj->loc), "unsupported property %s in "
                 "vhpi_get_str", vhpi_property_str(property));
      return NULL;
   }

missing_property:
   vhpi_error(vhpiError, &(obj->loc), "object does not have string property %s",
              vhpi_property_str(property));
   return NULL;
}

DLLEXPORT
vhpiRealT vhpi_get_real(vhpiRealPropertyT property,
                        vhpiHandleT handle)
{
   vhpi_clear_error();

   VHPI_TRACE("property=%s handle=%s", vhpi_property_str(property),
              handle_pp(handle));

   c_vhpiObject *obj = from_handle(handle);
   if (obj == NULL)
      return NAN;

   switch (property) {
   case vhpiFloatLeftBoundP:
   case vhpiFloatRightBoundP:
      {
         c_floatRange *fr = cast_floatRange(obj);
         if (fr == NULL)
            return NAN;

         if (property == vhpiFloatLeftBoundP)
            return fr->FloatLeftBound;
         else
            return fr->FloatRightBound;
      }

   default:
      vhpi_error(vhpiError, &(obj->loc), "invalid property %s in vhpi_get_real",
                 vhpi_property_str(property));
   }

   return NAN;
}

DLLEXPORT
vhpiPhysT vhpi_get_phys(vhpiPhysPropertyT property,
                        vhpiHandleT handle)
{
   vhpi_clear_error();

   VHPI_TRACE("property=%s handle=%s", vhpi_property_str(property),
              handle_pp(handle));

   const vhpiPhysT invalid = { 0, 0 };

   if (property == vhpiResolutionLimitP)
      return vhpiFS;

   c_vhpiObject *obj = from_handle(handle);
   if (obj == NULL)
      return invalid;

   switch (property) {
   case vhpiPhysValP:
      {
         c_objDecl *decl = cast_objDecl(obj);
         if (decl == NULL)
            return invalid;

         c_typeDecl *t = decl->Type->BaseType ?: decl->Type;
         c_physTypeDecl *td = cast_physTypeDecl(&(t->decl.object));
         if (td == NULL)
            return invalid;

         rt_signal_t *signal = vhpi_get_signal_objDecl(decl);
         if (signal == NULL)
            return invalid;

         uint64_t value;
         signal_expand(signal, &value, 1);

         return vhpi_phys_from_native(value);
      }

   case vhpiPhysLeftBoundP:
   case vhpiPhysRightBoundP:
      {
         c_physRange *pr = cast_physRange(obj);
         if (pr == NULL)
            return invalid;

         if (property == vhpiPhysLeftBoundP)
            return pr->PhysLeftBound;
         else
            return pr->PhysRightBound;
      }

   default:
      vhpi_error(vhpiError, &(obj->loc), "invalid property %s in vhpi_get_phys",
                 vhpi_property_str(property));
   }

   return invalid;
}

static bool vhpi_scalar_fits_format(vhpiFormatT format, int size)
{
   // Allow reading integral scalar values with a wider type
   switch (format) {
   case vhpiLogicVal:
   case vhpiSmallEnumVal:
   case vhpiCharVal:
      return size == 1;
   case vhpiEnumVal:
      return size <= 4;
   case vhpiIntVal:
      return size <= 4;
   case vhpiLongIntVal:
      return size <= 8;
   default:
      return false;
   }
}

DLLEXPORT
int vhpi_get_value(vhpiHandleT expr, vhpiValueT *value_p)
{
   vhpi_clear_error();

   VHPI_TRACE("expr=%s value_p=%p", handle_pp(expr), value_p);

   c_vhpiObject *obj = from_handle(expr);
   if (obj == NULL)
      return -1;

   int offset = 0;
   c_objDecl *decl = NULL;
   c_typeDecl *td;
   c_prefixedName *pn = is_prefixedName(obj);
   if (pn != NULL) {
      td = pn->name.expr.Type;
      c_indexedName *in = is_indexedName(obj);
      if (in)
         offset = in->offset;
   }
   else {
      decl = cast_objDecl(obj);
      if (decl == NULL)
         return 1;
      td = decl->Type;
   }

   if (td->format == (vhpiFormatT)-1) {
      vhpi_error(vhpiInternal, &(obj->loc), "type %s not supported in "
                 "vhpi_get_value", type_pp(td->type));
      return -1;
   }

   int size = td->size, num_elems = td->numElems;
   const unsigned char *value = NULL;
   switch (vhpi_get_prefix_kind(obj)) {
   case vhpiGenericDeclK:
   case vhpiConstDeclK:
      {
         if (td->wrapped) {
            ffi_dim_t *dims;
            vhpi_get_uarray(obj, (void **)&value, &dims);
            assert(num_elems == ffi_array_length(dims[0].length));
         }
         else if ((value = vhpi_get_value_ptr(obj)) == NULL)
            return -1;
      }
      break;

   case vhpiSigDeclK:
   case vhpiPortDeclK:
      {
         rt_signal_t *signal;
         if (pn != NULL)
            signal = vhpi_get_signal_prefixedName(pn);
         else
            signal = vhpi_get_signal_objDecl(decl);

         if (signal == NULL)
            return -1;

         value = signal_value(signal);
         size = signal_size(signal);
      }
      break;

   case vhpiConstParamDeclK:
   case vhpiVarParamDeclK:
      {
         vhpi_context_t *c = vhpi_context();
         assert(c->args != NULL);

         c_interfaceDecl *id = is_interfaceDecl(obj);
         assert(id != NULL);

         if (td->wrapped) {
            value = c->args[id->argslot].pointer;
            num_elems = ffi_array_length(c->args[id->argslot + 2].integer);
         }
         else if (td->IsComposite) {
            value = c->args[id->argslot].pointer;
            num_elems = td->numElems;
         }
         else
            value = (void *)&(c->args[id->argslot]);
      }
      break;

   default:
      vhpi_error(vhpiError, &(obj->loc), "class kind %s cannot be used with "
                 "vhpi_get_value", vhpi_class_str(obj->kind));
      return -1;
   }

   assert(td->IsComposite || num_elems == 1);
   assert(num_elems >= 0);

   if (value_p->format == vhpiObjTypeVal)
      value_p->format = td->format;
   else if (value_p->format == vhpiBinStrVal && td->map_str != NULL)
      value_p->format = vhpiBinStrVal;
   else if (value_p->format != td->format
            && !vhpi_scalar_fits_format(value_p->format, size)) {
      vhpi_error(vhpiError, &(obj->loc), "invalid format %s for object %s: "
                 "expecting %s", vhpi_format_str(value_p->format),
                 pn ? pn->name.Name : decl->decl.Name,
                 vhpi_format_str(td->format));
      return -1;
   }

   int64_t scalar = 0;
   switch (td->format) {
   case vhpiLogicVal:
   case vhpiSmallEnumVal:
   case vhpiCharVal:
      scalar = value[offset];
      break;
   case vhpiEnumVal:
#define READ_ENUM(type) scalar = ((const type *)value)[offset]
      FOR_ALL_SIZES(size, READ_ENUM);
      break;
   case vhpiIntVal:
      scalar = ((const vhpiIntT *)value)[offset];
      break;
   case vhpiLongIntVal:
      scalar = ((const vhpiLongIntT *)value)[offset];
      break;
   default:
      break;
   }

   switch (value_p->format) {
   case vhpiLogicVal:
      value_p->numElems = num_elems;
      value_p->value.enumv = scalar;
      return 0;

   case vhpiSmallEnumVal:
      value_p->numElems = num_elems;
      value_p->value.smallenumv = scalar;
      return 0;

   case vhpiEnumVal:
      value_p->numElems = num_elems;
      value_p->value.enumv = scalar;
      return 0;

   case vhpiCharVal:
      value_p->numElems = num_elems;
      value_p->value.ch = scalar;
      return 0;

   case vhpiIntVal:
      value_p->numElems = num_elems;
      value_p->value.intg = scalar;
      return 0;

   case vhpiLongIntVal:
      value_p->numElems = num_elems;
      value_p->value.longintg = scalar;
      return 0;

   case vhpiRealVal:
      value_p->numElems = num_elems;
      value_p->value.real = ((const double *)value)[offset];
      return 0;

   case vhpiLogicVecVal:
      {
         const int max = value_p->bufSize / sizeof(vhpiEnumT);
         if (max < num_elems)
            return num_elems * sizeof(vhpiEnumT);

         value_p->numElems = num_elems;

         const uint8_t *p = value + offset;
         for (int i = 0; i < value_p->numElems; i++)
            value_p->value.enumvs[i] = *p++;

         return 0;
      }

   case vhpiSmallEnumVecVal:
      {
         const int max = value_p->bufSize / sizeof(vhpiSmallEnumT);
         if (max < num_elems)
            return num_elems * sizeof(vhpiSmallEnumT);

         value_p->numElems = num_elems;

         const uint8_t *p = value + offset;
         for (int i = 0; i < value_p->numElems; i++)
            value_p->value.smallenumvs[i] = *p++;

         return 0;
      }

   case vhpiEnumVecVal:
      {
         const int max = value_p->bufSize / sizeof(vhpiEnumT);
         if (max < num_elems)
            return num_elems * sizeof(vhpiEnumT);

         value_p->numElems = num_elems;

#define READ_ENUMV(type) do {                                   \
            const type *p = ((const type *)value) + offset;     \
            for (int i = 0; i < value_p->numElems; i++)         \
               value_p->value.enumvs[i] = *p++;                 \
         } while (0)

         FOR_ALL_SIZES(size, READ_ENUMV);
         return 0;
      }

   case vhpiBinStrVal:
   case vhpiStrVal:
      {
         if (value_p->bufSize < num_elems + 1)
            return num_elems + 1;

         value_p->numElems = num_elems;

         const vhpiCharT *p = value + offset;
         for (int i = 0; i < value_p->numElems; i++) {
            if (value_p->format == vhpiBinStrVal)
               value_p->value.str[i] = td->map_str[*p++];
            else
               value_p->value.str[i] = *p++;
         }

         value_p->value.str[value_p->numElems] = '\0';
         return 0;
      }

   case vhpiRealVecVal:
      {
         if (value_p->bufSize / sizeof(vhpiRealT) < num_elems)
            return num_elems * sizeof(vhpiRealT);

         value_p->numElems = num_elems;

         const double *p = ((const double *)value) + offset;
         for (int i = 0; i < value_p->numElems; i++)
            value_p->value.reals[i] = *p++;

         return 0;
      }

   case vhpiIntVecVal:
      {
         if (value_p->bufSize / sizeof(vhpiIntT) < num_elems)
            return num_elems * sizeof(vhpiIntT);

         value_p->numElems = num_elems;

#define READ_INTGS(type) do {                                   \
            const type *p = ((const type *)value) + offset;     \
            for (int i = 0; i < value_p->numElems; i++)         \
               value_p->value.intgs[i] = *p++;                  \
         } while (0)

         FOR_ALL_SIZES(size, READ_INTGS);

         return 0;
      }

   default:
      vhpi_error(vhpiError, &(obj->loc), "unsupported format %s",
                 vhpi_format_str(value_p->format));
      return -1;
   }
}

DLLEXPORT
int vhpi_put_value(vhpiHandleT handle,
                   vhpiValueT *value_p,
                   vhpiPutValueModeT mode)
{
   // See LRM 2008 section 22.5.3 for discussion of semantics

   vhpi_clear_error();

   VHPI_TRACE("handle=%s value_p=%p mode=%s", handle_pp(handle), value_p,
              vhpi_put_value_mode_str(mode));

   c_vhpiObject *obj = from_handle(handle);
   if (obj == NULL)
      return 1;

   int offset = 0;
   rt_signal_t *signal = NULL;
   c_typeDecl *td = NULL;
   c_prefixedName *pn = NULL;
   c_funcDecl *func = NULL;
   c_varParamDecl *vpd = NULL;
   if ((pn = is_prefixedName(obj))) {
      if ((signal = vhpi_get_signal_prefixedName(pn)) == NULL)
         return 1;

      c_indexedName *in = is_indexedName(obj);
      if (in)
         offset = in->offset;

      td = pn->name.expr.Type;
   }
   else if ((func = is_funcDecl(obj)))
      td = func->ReturnType;
   else if ((vpd = is_varParamDecl(obj)))
      td = vpd->interface.objDecl.Type;
   else {
      c_objDecl *decl = cast_objDecl(obj);
      if (decl == NULL)
         return 1;

      switch (obj->kind) {
      case vhpiSigDeclK:
      case vhpiPortDeclK:
         if ((signal = vhpi_get_signal_objDecl(decl)) == NULL)
            return 1;
         break;
      default:
         break;
      }

      td = decl->Type;
   }

   if (mode == vhpiSizeConstraint) {
      if (func == NULL) {
         vhpi_error(vhpiError, &(obj->loc), "vhpiSizeConstraint is only valid "
                    "for function result");
         return 1;
      }
      else if (!func->ReturnType->wrapped) {
         vhpi_error(vhpiError, &(obj->loc), "function return type does not "
                    "have a size constraint");
         return 1;
      }

      vhpi_context_t *c = vhpi_context();
      c->args[0].pointer = tlab_alloc(c->tlab, value_p->numElems * td->size);
      c->args[1].integer = 1;
      c->args[2].integer = value_p->numElems;

      return 0;
   }

   void *ext LOCAL = NULL, *ptr = NULL;
   union {
      uint8_t  uint8_t_val;
      uint16_t uint16_t_val;
      uint32_t uint32_t_val;
      uint64_t uint64_t_val;
      int64_t  int64_t_val;
      double   double_val;
   } scalar = { .uint64_t_val = 0 };
   int num_elems = 0;

   switch (value_p->format) {
   case vhpiLogicVal:
      num_elems = 1;
      scalar.uint8_t_val = value_p->value.enumv;
      ptr = &scalar;
      break;

   case vhpiSmallEnumVal:
      num_elems = 1;
      scalar.uint8_t_val = value_p->value.smallenumv;
      ptr = &scalar;
      break;

   case vhpiEnumVal:
      num_elems = 1;
      ptr = &scalar;

#define STORE_ENUM(type) do {                            \
         scalar.type##_val = value_p->value.enumv;       \
      } while (0)

      FOR_ALL_SIZES(td->size, STORE_ENUM);
      break;

   case vhpiCharVal:
      num_elems = 1;
      scalar.uint8_t_val = value_p->value.ch;
      ptr = &scalar;
      break;

   case vhpiIntVal:
      num_elems = 1;
      scalar.int64_t_val = value_p->value.intg;
      ptr = &scalar;   // Assume little endian
      break;

   case vhpiRealVal:
      num_elems = 1;
      scalar.double_val = value_p->value.real;
      ptr = &scalar;
      break;

   case vhpiLogicVecVal:
      num_elems = value_p->bufSize / sizeof(vhpiEnumT);
      ext = ptr = xmalloc(num_elems);
      for (int i = 0; i < num_elems; i++)
         ((uint8_t *)ext)[i] = value_p->value.enumvs[i];
      break;

   case vhpiSmallEnumVecVal:
      num_elems = value_p->bufSize / sizeof(vhpiSmallEnumT);
      ext = ptr = xmalloc(num_elems);
      for (int i = 0; i < num_elems; i++)
         ((uint8_t *)ext)[i] = value_p->value.smallenumvs[i];
      break;

   case vhpiEnumVecVal:
      {
         num_elems = value_p->bufSize / sizeof(vhpiEnumT);
         ext = ptr = xmalloc_array(num_elems, td->size);

#define STORE_ENUMV(type) do {                                  \
            for (int i = 0; i < num_elems; i++)                 \
               ((type *)ext)[i] = value_p->value.enumvs[i];     \
         } while (0)

         FOR_ALL_SIZES(td->size, STORE_ENUMV);
         break;
      }

   case vhpiStrVal:
      num_elems = value_p->bufSize - 1;
      ext = ptr = xmalloc(num_elems);
      for (int i = 0; i < num_elems; i++)
         ((vhpiCharT *)ext)[i] = value_p->value.str[i];
      break;

   case vhpiRealVecVal:
      {
         num_elems = value_p->bufSize / sizeof(vhpiRealT);
         ext = ptr = xmalloc_array(num_elems, sizeof(double));
         for (int i = 0; i < num_elems; i++)
            ((double *)ext)[i] = value_p->value.reals[i];
         break;
      }

   case vhpiIntVecVal:
      {
         num_elems = value_p->bufSize / sizeof(vhpiIntT);
         ext = ptr = xmalloc_array(num_elems, sizeof(vhpiIntT));

#define STORE_INTGS(type) do {                                          \
            for (int i = 0; i < num_elems; i++)                         \
               ((type *)ext)[i] = (int64_t)value_p->value.intgs[i];     \
         } while (0)

         FOR_ALL_SIZES(td->size, STORE_INTGS);
         break;
      }

   default:
      vhpi_error(vhpiFailure, &(obj->loc), "value format %d not supported "
                 "in vhpi_put_value", value_p->format);
      return 1;
   }

   if (signal != NULL) {
      rt_model_t *model = vhpi_context()->model;
      if (!model_can_create_delta(model)) {
         vhpi_error(vhpiError, &(obj->loc), "cannot create delta cycle "
                    "during current simulation phase");
         return 1;
      }
      else if (offset + num_elems > signal_width(signal)) {
         vhpi_error(vhpiError, &(obj->loc),
                    "too many values (%d) for signal with %d elements",
                    num_elems, signal_width(signal));
         return 1;
      }

      switch (mode) {
      case vhpiForcePropagate:
         force_signal(model, signal, ptr, offset, num_elems);
         return 0;
      case vhpiDepositPropagate:
         sched_deposit(model, signal, ptr, offset, num_elems, 0, false);
         return 0;
      case vhpiRelease:
         release_signal(model, signal, offset, signal_width(signal));
         return 0;
      default:
         break;
      }
   }
   else if (func != NULL || vpd != NULL) {
      vhpi_context_t *c = vhpi_context();
      assert(c->args != NULL);

      const int slot = vpd ? vpd->interface.argslot : 0;

      switch (mode) {
      case vhpiForce:
      case vhpiForcePropagate:
      case vhpiDeposit:
      case vhpiDepositPropagate:
         if (td->IsScalar && vpd == NULL) {
            c->args[slot].integer = scalar.uint64_t_val;   // Function result
            return 0;
         }
         else if (td->IsScalar) {
            assert(td->size > 0 && td->size <= sizeof(uint64_t));
#define PUT_SCALAR(type) *(type *)c->args[slot].pointer = scalar.type##_val;
            FOR_ALL_SIZES(td->size, PUT_SCALAR);
            return 0;
         }
         else {
            const int64_t length = td->wrapped
               ? ffi_array_length(c->args[slot + 2].integer)
               : td->numElems;

            if (offset + num_elems > length) {
               vhpi_error(vhpiError, &(obj->loc), "too many values (%d) for "
                          "object with %"PRIi64" elements", num_elems, length);
               return 1;
            }

            memcpy(c->args[slot].pointer + offset * td->size, ext,
                   num_elems * td->size);
            return 0;
         }
      case vhpiRelease:
         return 0;   // Specified to have no effect
      default:
         break;
      }
   }

   vhpi_error(vhpiFailure, &(obj->loc), "mode %s not supported in "
              "vhpi_put_value", vhpi_put_value_mode_str(mode));
   return 1;
}

DLLEXPORT
int vhpi_protected_call(vhpiHandleT varHdl,
                        vhpiUserFctT userFct,
                        void *userData)
{
   VHPI_MISSING;
}

DLLEXPORT
int vhpi_schedule_transaction(vhpiHandleT drivHdl,
                              vhpiValueT *value_p,
                              uint32_t numValues,
                              vhpiTimeT *delayp,
                              vhpiDelayModeT delayMode,
                              vhpiTimeT *pulseRejp)
{
   VHPI_MISSING;
}

DLLEXPORT
int vhpi_format_value(const vhpiValueT *in_value_p,
                      vhpiValueT *out_value_p)
{
   VHPI_MISSING;
}

DLLEXPORT
void vhpi_get_time(vhpiTimeT *time_p, long *cycles)
{
   vhpi_clear_error();

   VHPI_TRACE("time_p=%p cycles=%p", time_p, cycles);

   unsigned deltas;
   const uint64_t now = model_now(vhpi_context()->model, &deltas);

   if (time_p != NULL) {
      time_p->high = now >> 32;
      time_p->low  = now & 0xffffffff;
   }

   if (cycles != NULL)
      *cycles = deltas;
}

DLLEXPORT
int vhpi_get_next_time(vhpiTimeT *time_p)
{
   vhpi_clear_error();

   VHPI_TRACE("time_p=%p", time_p);

   const uint64_t next = model_next_time(vhpi_context()->model);

   time_p->high = next >> 32;
   time_p->low  = next & 0xffffffff;

   return next == TIME_HIGH ? vhpiNoActivity : 0;
}

DLLEXPORT
int vhpi_control(vhpiSimControlT command, ...)
{
   vhpi_clear_error();

   VHPI_TRACE("command=%d", command);

   switch (command) {
   case vhpiFinish:
   case vhpiStop:
      notef("VHPI plugin requested end of simulation");
      model_stop(vhpi_context()->model);
      return 0;

   case vhpiReset:
      vhpi_error(vhpiFailure, NULL, "vhpiReset not supported");
      return 1;

   default:
      vhpi_error(vhpiFailure, NULL, "unsupported command in vhpi_control");
      return 1;
   }
}

DLLEXPORT
vhpiHandleT vhpi_create(vhpiClassKindT kind,
                        vhpiHandleT handle1,
                        vhpiHandleT handle2)
{
   VHPI_MISSING;
}

DLLEXPORT
int vhpi_get_foreignf_info(vhpiHandleT handle, vhpiForeignDataT *foreignDatap)
{
   VHPI_TRACE("handle=%s", handle_pp(handle));

   c_vhpiObject *obj = from_handle(handle);
   if (obj == NULL)
      return 1;

   c_foreignf *f = cast_foreignf(obj);
   if (f == NULL)
      return 1;

   *foreignDatap = f->data;
   return 0;
}

DLLEXPORT
vhpiHandleT vhpi_register_foreignf(vhpiForeignDataT *foreignDatap)
{
   VHPI_TRACE("kind=%d libraryName=%s modelName=%s", foreignDatap->kind,
              foreignDatap->libraryName, foreignDatap->modelName);

   switch (foreignDatap->kind) {
   case vhpiFuncF:
   case vhpiProcF:
      {
         c_foreignf *f = new_object(sizeof(c_foreignf), vhpiForeignfK);
         f->data = *foreignDatap;

         // Make a defensive copy of the passed-in strings
         f->data.libraryName = (char *)new_string(foreignDatap->libraryName);
         f->data.modelName = (char *)new_string(foreignDatap->modelName);

         vhpi_context_t *c = vhpi_context();
         APUSH(c->foreignfs, &(f->object));

         return user_handle_for(&(f->object));
      }

   default:
      vhpi_error(vhpiInternal, NULL, "foreign model kind not supported");
      return NULL;
   }
}

DLLEXPORT
size_t vhpi_get_data(int32_t id, void *dataLoc, size_t numBytes)
{
   VHPI_MISSING;
}

DLLEXPORT
size_t vhpi_put_data(int32_t id, void *dataLoc, size_t numBytes)
{
   VHPI_MISSING;
}

////////////////////////////////////////////////////////////////////////////////
// Model construction

#if 0
static c_literal *build_literal(tree_t t)
{
   switch (tree_subkind(t)) {
   case L_INT:
      {
         c_intLiteral *l = new_object(sizeof(c_intLiteral), vhpiPhysLiteralK);
         return &(l->literal);
      }
   case L_PHYSICAL:
      {
         c_physLiteral *l = new_object(sizeof(c_literal), vhpiPhysLiteralK);
         return &(l->literal);
      }
   default:
      fatal_trace("cannot build VHPI object for literal kind %d",
                  tree_subkind(t));
   }
}

static c_expr *build_expr(tree_t t)
{
   switch (tree_kind(t)) {
   case T_LITERAL:
      return &(build_literal(t)->expr);
   default:
      fatal_trace("cannot build VHPI expr for tree kind %s",
                  tree_kind_str(tree_kind(t)));
   }
}
#endif

static c_physRange *build_phys_range(tree_t t)
{
   const int64_t left = assume_int(tree_left(t));
   const int64_t right = assume_int(tree_right(t));
   const range_kind_t dir = tree_subkind(t) == RANGE_TO;
   const bool null = dir == RANGE_TO ? left > right : right > left;

   c_physRange *pr = new_object(sizeof(c_physRange), vhpiPhysRangeK);
   init_range(&(pr->range), dir, null, true);

   pr->PhysLeftBound  = vhpi_phys_from_native(left);
   pr->PhysRightBound = vhpi_phys_from_native(right);

   return pr;
}

static c_floatRange *build_float_range(tree_t r)
{
   double left;
   if (!folded_real(tree_left(r), &left))
      left = -INFINITY;

   double right;
   if (!folded_real(tree_right(r), &right))
      right = +INFINITY;

   const range_kind_t dir = tree_subkind(r) == RANGE_TO;
   const bool null = dir == RANGE_TO ? left > right : right > left;

   c_floatRange *fr = new_object(sizeof(c_floatRange), vhpiFloatRangeK);
   init_range(&(fr->range), dir, null, true);

   fr->FloatLeftBound  = left;
   fr->FloatRightBound = right;

   return fr;
}

static c_intRange *build_int_range(tree_t r)
{
   range_kind_t dir = RANGE_TO;
   int64_t low, high, left = 1, right = 0;
   if (folded_bounds(r, &low, &high)) {
      dir = tree_subkind(r);
      left = (dir == RANGE_TO) ? low : high;
      right = (dir == RANGE_TO) ? high : low;
   }
   else
      vhpi_error(vhpiInternal, tree_loc(r), "cannot get bounds for range");

   const bool null = dir == RANGE_TO ? left > right : right > left;

   c_intRange *ir = new_object(sizeof(c_intRange), vhpiIntRangeK);
   init_range(&(ir->range), dir == RANGE_TO, null, true);

   ir->LeftBound  = left;
   ir->RightBound = right;

   return ir;
}

static c_intRange *build_unconstrained(void)
{
   c_intRange *ir = new_object(sizeof(c_intRange), vhpiIntRangeK);
   ir->range.IsUnconstrained = vhpiTrue;
   return ir;
}

static c_typeDecl *build_arrayTypeDecl(type_t type, tree_t decl,
                                       c_abstractRegion *region,
                                       type_t parent, c_vhpiObject *obj,
                                       int nextdim)
{
   c_arrayTypeDecl *td =
      new_object(sizeof(c_arrayTypeDecl), vhpiArrayTypeDeclK);
   init_compositeTypeDecl(&(td->composite), decl, type, region);

   td->NumDimensions = dimension_of(type);
   td->composite.typeDecl.wrapped = !type_const_bounds(type);

   if (obj == NULL)
      obj = &(td->composite.typeDecl.decl.object);   // Use bounds var

   type_t elem = type_elem(type);
   if (type_is_array(elem) && is_anonymous_subtype(elem)) {
      // Anonymous subtype may need to access parent type to
      // get non-constant bounds
      td->ElemType = build_arrayTypeDecl(elem, decl, region, parent,
                                         obj, nextdim + td->NumDimensions);
   }
   else if (obj == NULL) {
      c_vhpiObject *tobj = &(td->composite.typeDecl.decl.object);
      td->ElemType = cached_typeDecl(elem, tobj);
   }
   else
      td->ElemType = cached_typeDecl(elem, obj);

   td->composite.typeDecl.size = td->ElemType->size;

   vhpi_list_reserve(&td->Constraints, td->NumDimensions);

   if (type_is_unconstrained(type)) {
      for (int i = 0; i < td->NumDimensions; i++) {
         c_intRange *ir = build_unconstrained();
         vhpi_list_add(&td->Constraints, &(ir->range.object));
      }
   }
   else if (type_const_bounds(type)) {
      td->composite.typeDecl.numElems = td->ElemType->numElems;

      for (int i = 0; i < td->NumDimensions; i++) {
         c_intRange *ir = build_int_range(range_of(type, i));
         td->composite.typeDecl.numElems *= range_len(ir);
         vhpi_list_add(&td->Constraints, &(ir->range.object));
      }
   }
   else {
      td->composite.typeDecl.numElems = td->ElemType->numElems;

      // Get the bounds from either the provided object or the bounds
      // variable in the enclosing region
      if (obj == NULL)
         vhpi_error(vhpiInternal, tree_loc(decl), "cannot get bounds for type");
      else {
         ffi_dim_t *bounds;
         vhpi_get_uarray(obj, NULL, &bounds);

         for (int i = 0; i < td->NumDimensions; i++) {
            const range_kind_t dir = ffi_array_dir(bounds[nextdim + i].length);
            const int64_t left = bounds[nextdim + i].left;
            const int64_t right = ffi_array_right(bounds[nextdim + i].left,
                                                  bounds[nextdim + i].length);

            const bool null = dir == RANGE_TO ? left > right : right > left;

            c_intRange *ir = new_object(sizeof(c_intRange), vhpiIntRangeK);
            init_range(&(ir->range), dir == RANGE_TO, null, true);

            ir->LeftBound  = left;
            ir->RightBound = right;

            td->composite.typeDecl.numElems *= range_len(ir);
            vhpi_list_add(&td->Constraints, &(ir->range.object));
         }
      }
   }

   hash_put(vhpi_context()->objcache, type, td);

   return &(td->composite.typeDecl);
}

static c_typeDecl *build_dynamicSubtype(c_typeDecl *base, void *ptr,
                                        vhpiClassKindT kind,
                                        c_abstractRegion *region)
{
   c_subTypeDecl *td = new_object(sizeof(c_arrayTypeDecl), vhpiSubtypeDeclK);
   init_typeDecl(&(td->typeDecl), base->decl.tree, base->type, region);

   assert(type_is_unconstrained(base->type));
   assert(base->IsUnconstrained);

   td->typeDecl.BaseType = base;
   td->typeDecl.IsUnconstrained = false;
   td->typeDecl.IsComposite = true;

   const bool is_signal =
      kind == vhpiPortDeclK || kind == vhpiSigDeclK;

   c_arrayTypeDecl *at = is_arrayTypeDecl(&(base->decl.object));
   if (at != NULL) {
      td->typeDecl.numElems = at->ElemType->numElems;
      td->typeDecl.wrapped = true;

      ffi_dim_t *bounds =
         ptr + (is_signal ? 2 * sizeof(int64_t) : sizeof(int64_t));

      vhpi_list_reserve(&td->Constraints, at->NumDimensions);

      for (int i = 0; i < at->NumDimensions; i++) {
         const range_kind_t dir = ffi_array_dir(bounds[i].length);
         const int64_t left = bounds[i].left;
         const int64_t right =
            ffi_array_right(bounds[i].left, bounds[i].length);
         const bool null = dir == RANGE_TO ? left > right : right > left;

         c_intRange *ir = new_object(sizeof(c_intRange), vhpiIntRangeK);
         init_range(&(ir->range), dir == RANGE_TO, null, true);

         ir->LeftBound  = left;
         ir->RightBound = right;

         td->typeDecl.numElems *= range_len(ir);
         vhpi_list_add(&td->Constraints, &(ir->range.object));
      }
   }

   c_recordTypeDecl *rt = is_recordTypeDecl(&(base->decl.object));
   if (rt != NULL) {
      const jit_layout_t *l =
         is_signal ? signal_layout_of(base->type) :layout_of(base->type);

      vhpiObjectListT *elems =
         expand_lazy_list(&(base->decl.object), &rt->RecordElems);

      vhpi_list_reserve(&td->Constraints, elems->count);

      for (int i = 0; i < elems->count; i++) {
         c_elemDecl *ed = is_elemDecl(elems->items[i]);
         assert(ed != NULL);

         if (ed->Type->IsUnconstrained) {
            void *fptr = ptr + l->parts[i].offset;
            c_typeDecl *sub = build_dynamicSubtype(ed->Type, fptr, kind, region);

            c_elemDecl *new = new_object(sizeof(c_elemDecl), vhpiElemDeclK);
            init_elemDecl(new, ed->decl.tree, sub, &rt->composite.typeDecl.decl);

            vhpi_list_add(&td->Constraints, &(new->decl.object));
         }
         else
            vhpi_list_add(&td->Constraints, &(ed->decl.object));
      }
   }

   return &(td->typeDecl);
}

static c_typeDecl *build_subTypeDecl(type_t type, tree_t where,
                                     c_abstractRegion *region,
                                     c_vhpiObject *obj)
{
   if (type_is_array(type)) {   // TODO: should this return c_subTypeDecl?
      type_t base = type;
      while (is_anonymous_subtype(base))
         base = type_base(base);   // Anonymous subtypes have no declaration

      c_typeDecl *td = build_arrayTypeDecl(type, where, region, base, obj, 0);
      if (type != base)
         td->decl.Name = td->decl.CaseName = new_string(type_pp(base));

      return td;
   }

   c_subTypeDecl *td = new_object(sizeof(c_subTypeDecl), vhpiSubtypeDeclK);
   init_typeDecl(&(td->typeDecl), where, type, region);

   hash_put(vhpi_context()->objcache, type, td);

   td->typeDecl.BaseType = cached_typeDecl(type_base_recur(type), NULL);
   td->typeDecl.IsAnonymous = is_anonymous_subtype(type);
   td->typeDecl.IsScalar = td->typeDecl.BaseType->IsScalar;
   td->typeDecl.IsComposite = td->typeDecl.BaseType->IsComposite;
   td->typeDecl.size = td->typeDecl.BaseType->size;

   td->isResolved = type_has_resolution(type);

   c_recordTypeDecl *rtd =
      is_recordTypeDecl(&(td->typeDecl.BaseType->decl.object));
   if (rtd != NULL) {
      vhpiObjectListT *elems =
         expand_lazy_list(&(td->typeDecl.BaseType->decl.object),
                          &rtd->RecordElems);

      vhpi_list_reserve(&td->Constraints, elems->count);

      for (int i = 0; i < elems->count; i++) {
         c_elemDecl *ed = is_elemDecl(elems->items[i]);
         assert(ed != NULL);

         if (ed->Type->IsUnconstrained) {
            tree_t cons = type_constraint_for_field(type, ed->decl.tree);
            if (cons != NULL) {
               c_abstractDecl *parent = &rtd->composite.typeDecl.decl;
               if (obj != NULL)
                   parent = is_abstractDecl(obj);
               assert(parent != NULL);

               c_elemDecl *new = new_object(sizeof(c_elemDecl), vhpiElemDeclK);
               init_elemDecl(new, ed->decl.tree, NULL, parent);

               vhpi_list_add(&td->Constraints, &(new->decl.object));

               new->Type = cached_typeDecl(tree_type(cons),
                                           &(new->decl.object));

               continue;
            }
         }

         vhpi_list_add(&td->Constraints, &(ed->decl.object));
      }
   }

   if (td->typeDecl.IsScalar && type_has_constraint(type)) {
      tree_t c = type_constraint(type);
      assert(tree_subkind(c) == C_RANGE);

      vhpi_list_reserve(&td->Constraints, 1);

      tree_t r = tree_range(c, 0);
      type_t rtype = tree_type(r);
      if (type_is_real(rtype)) {
         c_floatRange *fr = build_float_range(r);
         vhpi_list_add(&td->Constraints, &(fr->range.object));
      }
      else if (type_is_physical(rtype)) {
         c_physRange *pr = build_phys_range(r);
         vhpi_list_add(&td->Constraints, &(pr->range.object));
      }
      else {
         c_intRange *ir = build_int_range(r);
         vhpi_list_add(&td->Constraints, &(ir->range.object));
      }
   }

   return &(td->typeDecl);
}

static c_typeDecl *build_anonymousSubTypeDecl(type_t type,
                                              c_abstractRegion *region,
                                              c_vhpiObject *obj)
{
   assert(is_anonymous_subtype(type));
   assert(obj != NULL);

   c_abstractDecl *decl = is_abstractDecl(obj);
   assert(decl != NULL);

   c_typeDecl *td = build_subTypeDecl(type, decl->tree, region, obj);
   td->IsAnonymous = true;

   return td;
}

static c_typeDecl *build_typeDecl(tree_t decl, c_abstractRegion *region)
{
   type_t type = tree_type(decl);

   switch (type_kind(type)) {
   case T_INTEGER:
      {
         c_intTypeDecl *td =
            new_object(sizeof(c_intTypeDecl), vhpiIntTypeDeclK);
         init_scalarTypeDecl(&(td->scalar), decl, type, region);

         c_vhpiObject *tobj = &(td->scalar.typeDecl.decl.object);
         vhpi_list_add(&(region->decls.list), tobj);
         hash_put(vhpi_context()->objcache, type, td);

         c_intRange *ir = build_int_range(range_of(type, 0));
         td->constraint = &(ir->range);

         return &(td->scalar.typeDecl);
      }

   case T_ENUM:
      {
         c_enumTypeDecl *td =
            new_object(sizeof(c_enumTypeDecl), vhpiEnumTypeDeclK);
         init_scalarTypeDecl(&(td->scalar), decl, type, region);

         c_vhpiObject *tobj = &(td->scalar.typeDecl.decl.object);
         vhpi_list_add(&region->decls.list, tobj);
         hash_put(vhpi_context()->objcache, type, td);

         td->EnumLiterals.fn = vhpi_lazy_enum_literals;

         return &(td->scalar.typeDecl);
      }

   case T_PHYSICAL:
      {
         c_physTypeDecl *td =
            new_object(sizeof(c_physTypeDecl), vhpiPhysTypeDeclK);
         init_scalarTypeDecl(&(td->scalar), decl, type, region);

         c_vhpiObject *tobj = &(td->scalar.typeDecl.decl.object);
         vhpi_list_add(&region->decls.list, tobj);
         hash_put(vhpi_context()->objcache, type, td);

         td->constraint = &(build_phys_range(range_of(type, 0))->range);
         return &(td->scalar.typeDecl);
      }

   case T_REAL:
      {
         c_floatTypeDecl *td =
            new_object(sizeof(c_floatTypeDecl), vhpiFloatTypeDeclK);
         init_scalarTypeDecl(&(td->scalar), decl, type, region);

         c_vhpiObject *tobj = &(td->scalar.typeDecl.decl.object);
         vhpi_list_add(&region->decls.list, tobj);
         hash_put(vhpi_context()->objcache, type, td);

         td->constraint = &(build_float_range(range_of(type, 0))->range);
         return &(td->scalar.typeDecl);
      }

   case T_ARRAY:
      {
         c_arrayTypeDecl *td =
            new_object(sizeof(c_arrayTypeDecl), vhpiArrayTypeDeclK);
         init_compositeTypeDecl(&(td->composite), decl, type, region);

         c_vhpiObject *tobj = &(td->composite.typeDecl.decl.object);
         vhpi_list_add(&region->decls.list, tobj);
         hash_put(vhpi_context()->objcache, type, td);

         type_t elem = type_elem(type);
         if (is_anonymous_subtype(elem) && !type_const_bounds(elem))
            elem = type_base_recur(elem);

         td->NumDimensions = dimension_of(type);
         td->composite.typeDecl.wrapped = true;
         td->ElemType = cached_typeDecl(elem, tobj);
         td->composite.typeDecl.size = td->ElemType->size;

         vhpi_list_reserve(&td->Constraints, td->NumDimensions);

         for (int i = 0; i < td->NumDimensions; i++) {
            c_intRange *ir = build_unconstrained();
            vhpi_list_add(&td->Constraints, &(ir->range.object));
         }

         return &(td->composite.typeDecl);
      }

   case T_RECORD:
      {
         c_recordTypeDecl *td =
            new_object(sizeof(c_recordTypeDecl), vhpiRecordTypeDeclK);
         init_compositeTypeDecl(&(td->composite), decl, type, region);

         c_vhpiObject *tobj = &(td->composite.typeDecl.decl.object);
         vhpi_list_add(&region->decls.list, tobj);
         hash_put(vhpi_context()->objcache, type, td);

         td->RecordElems.fn = vhpi_lazy_fields;

         return &(td->composite.typeDecl);
      }

   case T_SUBTYPE:
      {
         assert(!is_anonymous_subtype(type));

         c_typeDecl *td = build_subTypeDecl(type, decl, region, NULL);

         vhpi_list_add(&region->decls.list, &(td->decl.object));
         assert(hash_get(vhpi_context()->objcache, type) == td);

         return td;
      }

   case T_INCOMPLETE:
      return NULL;   // Ignore it

   case T_ACCESS:
      {
         c_accessTypeDecl *td =
            new_object(sizeof(c_accessTypeDecl), vhpiAccessTypeDeclK);
         init_typeDecl(&td->typeDecl, decl, type, region);

         vhpi_list_add(&region->decls.list, &(td->typeDecl.decl.object));
         hash_put(vhpi_context()->objcache, type, td);

         type_t desig = type_designated(type);
         if (!type_is_incomplete(desig))
            td->ValType = cached_typeDecl(desig, NULL);

         return &(td->typeDecl);
      }

   case T_FILE:
      {
         c_fileTypeDecl *td =
            new_object(sizeof(c_fileTypeDecl), vhpiFileTypeDeclK);
         init_typeDecl(&td->typeDecl, decl, type, region);

         vhpi_list_add(&region->decls.list, &(td->typeDecl.decl.object));
         hash_put(vhpi_context()->objcache, type, td);

         td->ValType = cached_typeDecl(type_designated(type), NULL);

         return &(td->typeDecl);
      }

   default:
      fatal_trace("cannot build VHPI typeDecl for %s %s",
                  type_kind_str(type_kind(type)), type_pp(type));
   }
}

static c_typeDecl *cached_typeDecl(type_t type, c_vhpiObject *obj)
{
   hash_t *cache = vhpi_context()->objcache;
   c_typeDecl *d = hash_get(cache, type);
   if (d != NULL)
      return d;
   else if (is_anonymous_subtype(type)) {
      d = build_anonymousSubTypeDecl(type, NULL, obj);
      assert(hash_get(cache, type) == d);
      return d;
   }
   else {
      c_designUnit *du = cached_designUnit(type_container(type));
      expand_lazy_list(&(du->region.object), &(du->region.decls));

      if ((d = hash_get(cache, type)) == NULL)
         fatal_trace("cannot find cached type for %s", type_pp(type));

      return d;
   }
}

static c_designUnit *build_designUnit(tree_t t)
{
   switch (tree_kind(t)) {
   case T_ENTITY:
      {
         c_entityDecl *entity =
            new_object(sizeof(c_entityDecl), vhpiEntityDeclK);
         init_entityDecl(entity, t);

         entity->designUnit.region.decls.fn = vhpi_lazy_decls;

         return &(entity->designUnit);
      }

   case T_ARCH:
      {
         c_designUnit *primary = cached_designUnit(tree_primary(t));

         c_secondaryUnit *secondary =
            new_object(sizeof(c_secondaryUnit), vhpiArchBodyK);
         init_secondaryUnit(secondary, t, primary);

         secondary->designUnit.region.decls.fn = vhpi_lazy_decls;

         return &(secondary->designUnit);
      }

   case T_PACKAGE:
      {
         c_packDecl *pack = new_object(sizeof(c_packDecl), vhpiPackDeclK);
         init_packDecl(pack, t);

         pack->designUnit.region.decls.fn = vhpi_lazy_decls;

         return &(pack->designUnit);
      }

   default:
      fatal_trace("unsupported tree kind %s in build_designUnit",
                  tree_kind_str(tree_kind(t)));
   }
}

static c_designUnit *cached_designUnit(tree_t t)
{
   assert(is_design_unit(t));

   hash_t *cache = vhpi_context()->objcache;
   c_designUnit *du = hash_get(cache, t);
   if (du == NULL) {
      du = build_designUnit(t);
      hash_put(cache, t, du);
   }

   return du;
}

static void build_genericDecl(tree_t generic, int pos,
                              c_abstractRegion *region)
{
   c_genericDecl *g = new_object(sizeof(c_genericDecl), vhpiGenericDeclK);
   init_interfaceDecl(&(g->interface), generic, pos, region);

   g->IsLocal = (tree_kind(region->tree) == T_COMPONENT);
   g->IsVital = false;
   g->Mode = mode_map[tree_subkind(generic)];

   vhpi_list_add(&region->decls.list, &(g->interface.objDecl.decl.object));
}

static c_constParamDecl *build_constParamDecl(tree_t param, int pos)
{
   c_constParamDecl *p = new_object(sizeof(c_constParamDecl),
                                    vhpiConstParamDeclK);
   init_interfaceDecl(&(p->interface), param, pos, NULL);

   p->Mode = mode_map[tree_subkind(param)];
   return p;
}

static c_varParamDecl *build_varParamDecl(tree_t param, int pos)
{
   c_varParamDecl *p = new_object(sizeof(c_varParamDecl), vhpiVarParamDeclK);
   init_interfaceDecl(&(p->interface), param, pos, NULL);

   p->Mode = mode_map[tree_subkind(param)];
   return p;
}

static void build_portDecl(tree_t port, int pos,
                           c_abstractRegion *region)
{
   c_portDecl *p = new_object(sizeof(c_portDecl), vhpiPortDeclK);
   init_interfaceDecl(&(p->interface), port, pos, region);

   p->Mode = mode_map[tree_subkind(port)];

   vhpi_list_add(&region->decls.list, &(p->interface.objDecl.decl.object));
}

static void build_signalDecl(tree_t decl, c_abstractRegion *region)
{
   c_sigDecl *s = new_object(sizeof(c_sigDecl), vhpiSigDeclK);
   init_objDecl(&(s->objDecl), decl, region);

   vhpi_list_add(&region->decls.list, &(s->objDecl.decl.object));
}

static c_constDecl *build_constDecl(tree_t decl, c_abstractRegion *region)
{
   c_constDecl *cd = new_object(sizeof(c_constDecl), vhpiConstDeclK);
   init_objDecl(&(cd->objDecl), decl, region);

   cd->IsDeferred = !tree_has_value(decl);

   vhpi_list_add(&region->decls.list, &(cd->objDecl.decl.object));
   return cd;
}

static void build_paramDecls(tree_t decl, int first, c_subpDecl *subp)
{
   const int nparams = tree_ports(decl);
   vhpi_list_reserve(&subp->Params, nparams);

   for (int i = 0, slot = first; i < nparams; i++) {
      tree_t p = tree_port(decl, i);
      c_typeDecl *td = NULL;
      switch (tree_class(p)) {
      case C_CONSTANT:
         {
            c_constParamDecl *cpd = build_constParamDecl(p, i);
            cpd->interface.argslot = slot;
            vhpi_list_add(&subp->Params, &(cpd->interface.objDecl.decl.object));
            td = cpd->interface.objDecl.Type;
         }
         break;
      case C_VARIABLE:
         {
            c_varParamDecl *vpd = build_varParamDecl(p, i);
            vpd->interface.argslot = slot;
            vhpi_list_add(&subp->Params, &(vpd->interface.objDecl.decl.object));
            td = vpd->interface.objDecl.Type;
         }
         break;
      default:
         fatal_at(tree_loc(p), "unsupported parameter class");
      }

      slot += td->wrapped ? 1 + 2*dimension_of(td->type) : 1;
   }
}

static c_funcDecl *build_funcDecl(tree_t decl)
{
   c_funcDecl *f = new_object(sizeof(c_funcDecl), vhpiFuncDeclK);
   init_subpDecl(&(f->subpDecl), decl);

   build_paramDecls(decl, 1, &(f->subpDecl));

   f->IsPure = !(tree_flags(decl) & TREE_F_IMPURE);
   f->ReturnType = cached_typeDecl(type_result(tree_type(decl)), NULL);

   return f;
}

static c_procDecl *build_procDecl(tree_t decl)
{
   c_procDecl *f = new_object(sizeof(c_funcDecl), vhpiProcDeclK);
   init_subpDecl(&(f->subpDecl), decl);

   build_paramDecls(decl, 2, &(f->subpDecl));

   return f;
}

static c_abstractRegion *build_blockStmt(tree_t t, c_abstractRegion *region)
{
   c_blockStmt *bs = new_object(sizeof(c_blockStmt), vhpiBlockStmtK);
   init_abstractRegion(&(bs->region), region, t);
   init_stmt(&(bs->stmt), t);

   if (tree_decls(t) > 1) {
      tree_t d1 = tree_decl(t, 1);
      bs->IsGuarded = (tree_kind(d1) == T_IMPLICIT_SIGNAL
                       && tree_subkind(d1) == IMPLICIT_GUARD);
   }

   vhpi_list_add(&region->stmts.list, &(bs->region.object));

   return &(bs->region);
}

static c_abstractRegion *build_compInstStmt(tree_t t, tree_t inst,
                                            c_abstractRegion *region)
{
   assert(tree_kind(t) == T_BLOCK);

   tree_t inner = t;
   c_designUnit *du = NULL;
   switch (tree_kind(inst)) {
   case T_ARCH:
      du = cached_designUnit(inst);
      break;
   case T_COMPONENT:
      if (tree_stmts(t) >= 1) {
         inner = tree_stmt(t, 0);
         assert(tree_kind(inner) == T_BLOCK);

         tree_t h = tree_decl(inner, 0);
         assert(tree_kind(h) == T_HIER);

         du = cached_designUnit(tree_ref(h));
      }
      break;
   default:
      fatal_trace("unexpected instance kind %s in build_compInstStmt",
                  tree_kind_str(tree_kind(inst)));
   }

   c_compInstStmt *c = new_object(sizeof(c_compInstStmt), vhpiCompInstStmtK);
   init_designInstUnit(&(c->designInstUnit), region, t, du);
   init_stmt(&(c->stmt), t);

   // Make sure all lookups happen in the implicit inner region
   (void)vhpi_get_case_name(&c->designInstUnit.region.object);
   (void)vhpi_get_full_case_name(&c->designInstUnit.region.object);
   c->designInstUnit.region.tree = inner;

   vhpi_list_add(&region->stmts.list, &(c->designInstUnit.region.object));

   return &(c->designInstUnit.region);
}

static c_abstractRegion *build_forGenerate(tree_t t, c_abstractRegion *region)
{
   c_forGenerate *g = new_object(sizeof(c_forGenerate), vhpiForGenerateK);
   init_abstractRegion(&(g->region), region, t);
   init_stmt(&(g->stmt), t);

   assert(tree_generics(t) == 1);
   assert(tree_genmaps(t) == 1);

   tree_t index = tree_value(tree_genmap(t, 0));
   g->GenerateIndex = assume_int(index);

   vhpi_list_reserve(&(g->region.decls.list), tree_decls(t) + 1);

   tree_t g0 = tree_generic(t, 0);
   g->ParamDecl = build_constDecl(g0, &(g->region));

   vhpi_list_add(&region->stmts.list, &(g->region.object));

   return &(g->region);
}

static c_abstractRegion *build_ifGenerate(tree_t t, c_abstractRegion *region)
{
   c_ifGenerate *g = new_object(sizeof(c_forGenerate), vhpiIfGenerateK);
   init_abstractRegion(&(g->region), region, t);
   init_stmt(&(g->stmt), t);

   vhpi_list_reserve(&(g->region.decls.list), tree_decls(t));

   vhpi_list_add(&region->stmts.list, &(g->region.object));

   return &(g->region);
}

static void build_packInst(tree_t inst, c_abstractRegion *region)
{
   c_designUnit *du = cached_designUnit(tree_ref(inst));

   c_packInst *pi = new_object(sizeof(c_packInst), vhpiPackInstK);
   init_designInstUnit(&(pi->designInstUnit), region, inst, du);
   pi->designInstUnit.region.decls.fn = vhpi_lazy_decls;

   // Must expand eagerly otherwise cached_typeDecl cannot find types
   // declared in this package
   expand_lazy_list(&(pi->designInstUnit.region.object),
                    &(pi->designInstUnit.region.decls));
}

static void vhpi_lazy_selected_names(c_vhpiObject *obj)
{
   c_typeDecl *type = NULL;
   vhpiObjectListT *list = NULL;

   c_name *n = is_name(obj);
   if (n != NULL) {
      list = &(n->SelectedNames.list);
      type = n->expr.Type;
   }

   c_objDecl *od = is_objDecl(obj);
   if (od != NULL) {
      list = &(od->SelectedNames.list);
      type = od->Type;
   }

   assert(list != NULL && type != NULL);
   assert(list->count == 0);

   c_subTypeDecl *std = is_subTypeDecl(&(type->decl.object));
   if (std != NULL) {
      vhpi_list_reserve(list, std->Constraints.count);

      for (int i = 0; i < std->Constraints.count; i++) {
         c_elemDecl *ed = is_elemDecl(std->Constraints.items[i]);
         assert(ed != NULL);

         c_selectedName *sn =
            new_object(sizeof(c_selectedName), vhpiSelectedNameK);
         init_selectedName(sn, obj, ed);

         vhpi_list_add(list, &(sn->prefixedName.name.expr.object));
      }
   }

   c_recordTypeDecl *rtd = is_recordTypeDecl(&(type->decl.object));
   if (rtd != NULL) {
      vhpiObjectListT *elems =
         expand_lazy_list(&(type->decl.object), &(rtd->RecordElems));

      vhpi_list_reserve(list, elems->count);

      for (int i = 0; i < elems->count; i++) {
         c_elemDecl *ed = is_elemDecl(elems->items[i]);
         assert(ed != NULL);

         c_selectedName *sn =
            new_object(sizeof(c_selectedName), vhpiSelectedNameK);
         init_selectedName(sn, obj, ed);

         vhpi_list_add(list, &(sn->prefixedName.name.expr.object));
      }
   }
}

static void vhpi_lazy_indexed_names(c_vhpiObject *obj)
{
   c_typeDecl *type = NULL;
   vhpiObjectListT *list = NULL;

   c_name *n = is_name(obj);
   if (n != NULL) {
      list = &(n->IndexedNames.list);
      type = n->expr.Type;
   }

   c_objDecl *od = is_objDecl(obj);
   if (od != NULL) {
      list = &(od->IndexedNames.list);
      type = od->Type;
   }

   assert(list != NULL && type != NULL);
   assert(list->count == 0);

   vhpiObjectListT *Constraints;
   c_subTypeDecl *std = is_subTypeDecl(&(type->decl.object));
   c_arrayTypeDecl *atd = is_arrayTypeDecl(&(type->decl.object));
   if (std != NULL) {
      Constraints = &(std->Constraints);
      atd = is_arrayTypeDecl(&(type->BaseType->decl.object));
      if (atd == NULL)
         return;
   }
   else if (atd != NULL)
      Constraints = &(atd->Constraints);
   else
      return;

   if (Constraints->count == 0)
      return;

   size_t count = 1;
   vhpiIntT *lens LOCAL = xmalloc_array(Constraints->count, sizeof(vhpiIntT));
   for (int i = 0; i < Constraints->count; i++) {
      c_intRange *ir = is_intRange(Constraints->items[i]);
      assert(ir != NULL);

      if ((lens[i] = range_len(ir)) == 0)
         return;

      count *= lens[i];
   }

   vhpi_list_reserve(list, count);

   int pos = 0;
   vhpiIntT *indices LOCAL =
      xcalloc_array(Constraints->count, sizeof(vhpiIntT));
   do {
      c_indexedName *in = new_object(sizeof(c_indexedName), vhpiIndexedNameK);
      init_indexedName(in, atd->ElemType, obj, Constraints, indices);
      vhpi_list_add(list, &(in->prefixedName.name.expr.object));

      for (pos = Constraints->count - 1; pos >= 0; pos--) {
         indices[pos]++;
         if (indices[pos] >= lens[pos])
            indices[pos] = 0;
         else
            break;
      }
   } while (pos > 0 || indices[0] != 0);
}

static void vhpi_lazy_enum_literals(c_vhpiObject *obj)
{
   c_enumTypeDecl *td = is_enumTypeDecl(obj);
   assert(td != NULL);

   const int nlits = type_enum_literals(td->scalar.typeDecl.type);
   vhpi_list_reserve(&td->EnumLiterals.list, nlits);

   for (int i = 0; i < nlits; i++) {
      tree_t lit = type_enum_literal(td->scalar.typeDecl.type, i);
      c_enumLiteral *el = new_object(sizeof(c_enumLiteral), vhpiEnumLiteralK);
      init_enumLiteral(el, lit, td);
      vhpi_list_add(&td->EnumLiterals.list, &(el->decl.object));
   }
}

static void vhpi_lazy_fields(c_vhpiObject *obj)
{
   c_recordTypeDecl *td = is_recordTypeDecl(obj);
   assert(td != NULL);

   const int nfields = type_fields(td->composite.typeDecl.type);
   vhpi_list_reserve(&td->RecordElems.list, nfields);

   for (int i = 0; i < nfields; i++) {
      tree_t f = type_field(td->composite.typeDecl.type, i);
      type_t ft = tree_type(f);

      c_elemDecl *ed = new_object(sizeof(c_elemDecl), vhpiElemDeclK);
      init_elemDecl(ed, f, NULL, &td->composite.typeDecl.decl);

      vhpi_list_add(&td->RecordElems.list, &(ed->decl.object));

      ed->Type = cached_typeDecl(ft, &(ed->decl.object));
      td->composite.typeDecl.numElems += ed->Type->numElems;
   }
}

// A component instance bound to a module from the native Verilog parser
// (a T_VERILOG unit): VHPI does not model Verilog
static bool is_verilog_comp_inst(tree_t block, tree_t h)
{
   if (tree_subkind(h) != T_COMPONENT || tree_stmts(block) < 1)
      return false;

   tree_t inner = tree_stmt(block, 0);
   if (tree_kind(inner) != T_BLOCK || tree_decls(inner) < 1)
      return false;

   tree_t ih = tree_decl(inner, 0);
   return tree_kind(ih) == T_HIER && tree_kind(tree_ref(ih)) == T_VERILOG;
}

static void vhpi_lazy_stmts(c_vhpiObject *obj)
{
   c_abstractRegion *r = is_abstractRegion(obj);
   assert(r != NULL);

   const int nstmts = tree_stmts(r->tree);
   vhpi_list_reserve(&r->stmts.list, nstmts);

   for (int i = 0; i < nstmts; i++) {
      tree_t s = tree_stmt(r->tree, i);
      switch (tree_kind(s)) {
      case T_BLOCK:
         {
            tree_t h = tree_decl(s, 0);
            assert(tree_kind(h) == T_HIER);

            c_abstractRegion *sub = NULL;
            switch (tree_subkind(h)) {
            case T_BLOCK:
               sub = build_blockStmt(s, r);
               sub->stmts.fn = vhpi_lazy_stmts;
               sub->decls.fn = vhpi_lazy_decls;
               break;
            case T_COMPONENT:
               if (is_verilog_comp_inst(s, h)) {
                  static bool noted = false;
                  if (!noted) {
                     notef("instance %s is a Verilog module, which VHPI does "
                           "not model: it and any other Verilog instance are "
                           "left out of the VHPI hierarchy",
                           istr(tree_ident(s)));
                     noted = true;
                  }
                  continue;
               }
               // Fall-through
            case T_ARCH:
               sub = build_compInstStmt(s, tree_ref(h), r);
               sub->stmts.fn = vhpi_lazy_stmts;
               sub->decls.fn = vhpi_lazy_decls;
               break;
            case T_FOR_GENERATE:
               sub = build_forGenerate(s, r);
               sub->stmts.fn = vhpi_lazy_stmts;
               sub->decls.fn = vhpi_lazy_decls;
               break;
            case T_CASE_GENERATE:  // No VHPI kind for this
            case T_IF_GENERATE:
               sub = build_ifGenerate(s, r);
               sub->stmts.fn = vhpi_lazy_stmts;
               sub->decls.fn = vhpi_lazy_decls;
               break;
            default:
               continue;
            }
         }
         break;
      default:
         break;
      }
   }
}

static void vhpi_lazy_decls(c_vhpiObject *obj)
{
   c_abstractRegion *r = is_abstractRegion(obj);
   assert(r != NULL);

   int ndecls = tree_decls(r->tree), nports = 0, ngenerics = 0;

   switch (obj->kind) {
   case vhpiRootInstK:
   case vhpiCompInstStmtK:
   case vhpiEntityDeclK:
   case vhpiBlockStmtK:
      nports = tree_ports(r->tree);
      // Fall-through
   case vhpiPackDeclK:
      ngenerics = tree_generics(r->tree);
      break;
   default:
      break;
   }

   vhpi_list_reserve(&r->decls.list, ndecls + nports + ngenerics);

   for (int i = 0; i < nports; i++) {
      tree_t p = tree_port(r->tree, i);
      build_portDecl(p, i, r);
   }

   for (int i = 0; i < ngenerics; i++) {
      tree_t g = tree_generic(r->tree, i);
      build_genericDecl(g, i, r);
   }

   for (int i = 0; i < ndecls; i++) {
      tree_t d = tree_decl(r->tree, i);
      switch (tree_kind(d)) {
      case T_SIGNAL_DECL:
         build_signalDecl(d, r);
         break;
      case T_CONST_DECL:
         build_constDecl(d, r);
         break;
      case T_TYPE_DECL:
      case T_SUBTYPE_DECL:
         build_typeDecl(d, r);
         break;
      case T_PACK_INST:
         build_packInst(d, r);
         break;
      default:
         break;
      }
   }
}

static void vhpi_build_deps_cb(tree_t unit, void *ctx)
{
   hset_t *visited = ctx;

   if (hset_contains(visited, unit))
      return;

   hset_insert(visited, unit);

   if (tree_kind(unit) == T_PACKAGE) {
      c_designUnit *pack = cached_designUnit(unit);
      assert(pack->region.object.kind == vhpiPackDeclK);

      c_packInst *pi = new_object(sizeof(c_packInst), vhpiPackInstK);
      init_designInstUnit(&(pi->designInstUnit), NULL, unit, pack);

      pi->designInstUnit.region.decls.fn = vhpi_lazy_decls;

      vhpi_context_t *c = vhpi_context();
      assert(hash_get(c->objcache, unit) == pack);
      hash_put(c->objcache, unit, pi);

      APUSH(c->packages, &(pi->designInstUnit.region.object));
   }

   tree_walk_deps(unit, vhpi_build_deps_cb, visited);
}

static void vhpi_run_callbacks(int32_t reason, int32_t rep)
{
   vhpi_context_t *c = vhpi_context();

   const int orig_count = c->callbacks.count;
   int wptr = 0;
   for (int i = 0; i < orig_count; i++) {
      vhpiHandleT handle = c->callbacks.items[i];

      handle_slot_t *slot = decode_handle(c, handle);
      if (slot == NULL)
         continue;

      assert(slot->kind == HANDLE_INTERNAL);

      c_callback *cb = is_callback(slot->obj);
      assert(cb != NULL);

      if (cb->Reason == reason)
         vhpi_global_cb(c->model, handle);
      else if (cb->Reason == rep) {
         vhpi_global_cb(c->model, handle);
         c->callbacks.items[wptr++] = handle;
      }
      else
         c->callbacks.items[wptr++] = handle;
   }

   // Callbacks may register additional callbacks
   for (int i = orig_count; i < c->callbacks.count; i++)
      c->callbacks.items[wptr++] = c->callbacks.items[i];

   ATRIM(c->callbacks, wptr);
}

static void vhpi_initialise_cb(rt_model_t *m, void *arg)
{
   vhpi_context_t *c = arg;
   vhpi_clear_error();

   assert(tree_kind(c->top) == T_ELAB);

   tree_t b0 = tree_stmt(c->top, 0);
   if (tree_kind(b0) == T_VERILOG)
      fatal_at(tree_loc(b0), "Verilog top-level modules are not supported "
               "by VHPI");

   assert(tree_kind(b0) == T_BLOCK);

   tree_t h = tree_decl(b0, 0);
   assert(tree_kind(h) == T_HIER);

   tree_t s = tree_ref(h);
   if (tree_kind(s) == T_VERILOG) {
      // A top-level module from the native Verilog parser (nvc -a x.v
      // falls back to it when sv2ghdl cannot translate a file).  VHPI does
      // not model Verilog: there is no root instance, and a plugin asking
      // for one gets a VHPI error (vhpi_handle); one that only exports
      // foreign subprograms works.
      c->vlog_top = s;
      notef("the top-level unit %s is a Verilog module, which VHPI does not "
            "model: VHPI plugins get no root instance",
            istr(tree_ident(s)));
      vhpi_run_callbacks(vhpiCbEndOfInitialization, 0);
      return;
   }

   assert(tree_kind(s) == T_ARCH);

   c_designUnit *du = cached_designUnit(s);

   c->root = new_object(sizeof(c_rootInst), vhpiRootInstK);
   init_designInstUnit(&(c->root->designInstUnit), NULL, b0, du);

   c_abstractRegion *region = &(c->root->designInstUnit.region);
   region->stmts.fn = vhpi_lazy_stmts;
   region->decls.fn = vhpi_lazy_decls;

   vhpi_run_callbacks(vhpiCbEndOfInitialization, 0);
}

static void vhpi_phase_cb(rt_model_t *m, void *arg)
{
   const int32_t reason = (intptr_t)arg;

   int32_t rep = 0;
   switch (reason) {
   case vhpiCbEndOfProcesses:      rep = vhpiCbRepEndOfProcesses; break;
   case vhpiCbLastKnownDeltaCycle: rep = vhpiCbRepLastKnownDeltaCycle; break;
   case vhpiCbNextTimeStep:        rep = vhpiCbRepNextTimeStep; break;
   case vhpiCbEndOfTimeStep:       rep = vhpiCbRepEndOfTimeStep; break;
   case vhpiCbStartOfNextCycle:    rep = vhpiCbRepStartOfNextCycle; break;
   }

   vhpi_run_callbacks(reason, rep);

   switch (reason) {
   case vhpiCbEndOfProcesses:
   case vhpiCbLastKnownDeltaCycle:
   case vhpiCbNextTimeStep:
   case vhpiCbEndOfTimeStep:
   case vhpiCbStartOfNextCycle:
      model_set_phase_cb(m, vhpi_get_phase(reason), vhpi_phase_cb,
                          (void *)(intptr_t)reason);
      break;
   }
}

vhpi_context_t *vhpi_context_new(void)
{
   assert(global_context == NULL);

   vhpi_context_t *c = global_context = xcalloc(sizeof(vhpi_context_t));
   c->objcache = hash_new(128);
   c->pool     = pool_new();

   return c;
}

void vhpi_context_initialise(vhpi_context_t *c, tree_t top, rt_model_t *model,
                             jit_t *jit, int argc, char **argv)
{
   assert(c->model == NULL);
   assert(c->top == NULL);
   assert(c->jit == NULL);

   c->model = model;
   c->top   = top;
   c->jit   = jit;
   c->tool  = new_object(sizeof(c_tool), vhpiToolK);

   vhpi_list_reserve(&c->tool->argv, argc);

   for (int i = 0; i < argc; i++) {
      c_argv *arg = new_object(sizeof(c_argv), vhpiArgvK);
      arg->StrVal = new_string(argv[i]);
      vhpi_list_add(&c->tool->argv, &(arg->object));
   }

   hset_t *visited = hset_new(64);
   tree_walk_deps(c->top, vhpi_build_deps_cb, visited);
   hset_free(visited);

   model_set_phase_cb(model, END_OF_INITIALISATION, vhpi_initialise_cb, c);

   static const int32_t reasons[] = {
      vhpiCbStartOfSimulation,
      vhpiCbEndOfSimulation,
      vhpiCbNextTimeStep,
      vhpiCbEndOfTimeStep,
      vhpiCbStartOfNextCycle,
      vhpiCbLastKnownDeltaCycle,
      vhpiCbEndOfProcesses
   };

   for (size_t i = 0; i < ARRAY_LEN(reasons); i++)
      model_set_phase_cb(model, vhpi_get_phase(reasons[i]),
                          vhpi_phase_cb, (void *)(uintptr_t)reasons[i]);
}

static void vhpi_handles_diag(vhpi_context_t *c, diag_t *d, handle_kind_t kind)
{
   for (int i = 0; i < c->num_handles; i++) {
      handle_slot_t *slot = &(c->handles[i]);
      if (slot->obj == NULL || slot->kind != kind)
         continue;

      diag_printf(d, "\n%s", handle_pp(encode_handle(slot, i)));

      c_refcounted *rc = is_refcounted(slot->obj);
      if (rc != NULL)
         diag_printf(d, " with %d reference%s", rc->refcount,
                     rc->refcount != 1 ? "s" : "");
   }
}

static void vhpi_check_leaks(vhpi_context_t *c)
{
   int nuser = 0, ninternal UNUSED = 0;
   for (int i = 0; i < c->num_handles; i++) {
      if (c->handles[i].obj == NULL)
         continue;
      else if (c->handles[i].kind == HANDLE_INTERNAL)
         ninternal++;
      else
         nuser++;
   }

   if (nuser > 0) {
      diag_t *d = diag_new(DIAG_WARN, NULL);
      diag_printf(d, "VHPI program exited with %d active handles", nuser);
      vhpi_handles_diag(c, d, HANDLE_USER);
      diag_emit(d);
   }

#ifdef DEBUG
   if (ninternal > 0) {
      diag_t *d = diag_new(DIAG_DEBUG, NULL);
      diag_printf(d, "VHPI program exited with %d active internal handles",
                  ninternal);
      vhpi_handles_diag(c, d, HANDLE_INTERNAL);
      diag_emit(d);
   }
#endif
}

void vhpi_context_free(vhpi_context_t *c)
{
   for (int i = 0; i < c->foreignfs.count; i++) {
      c_foreignf *f = is_foreignf(c->foreignfs.items[i]);
      assert(f != NULL);
      drop_handle(c, f->handle);
   }
   ACLEAR(c->foreignfs);

   for (int i = 0; i < c->callbacks.count; i++)
      drop_handle(c, c->callbacks.items[i]);
   ACLEAR(c->callbacks);

   ACLEAR(c->packages);
   ACLEAR(c->recycle);

   if (opt_get_int(OPT_PLI_DEBUG))
      vhpi_check_leaks(c);

   assert(c == global_context);
   global_context = NULL;

   if (c->strtab != NULL)
      shash_free(c->strtab);

#ifdef DEBUG
   size_t alloc, npages;
   pool_stats(c->pool, &alloc, &npages);
   if (npages > 0)
      debugf("VHPI allocated %zu bytes in %zu pages", alloc, npages);
#endif

   if (c->declsets != NULL) {
      hash_iter_t it = HASH_BEGIN;
      const void *key;
      void *value;
      while (hash_iter(c->declsets, &it, &key, &value))
         hset_free(value);
      hash_free(c->declsets);
   }

   hash_free(c->objcache);
   pool_free(c->pool);
   free(c->handles);
   free(c);
}

////////////////////////////////////////////////////////////////////////////////
// Foreign function interface

vhpiHandleT vhpi_bind_foreign(const char *obj_lib, const char *model,
                              tree_t where)
{
   vhpi_context_t *c = vhpi_context();
   for (int i = 0; i < c->foreignfs.count; i++) {
      c_foreignf *f = cast_foreignf(c->foreignfs.items[i]);
      if (strcmp(f->data.libraryName, obj_lib))
         continue;
      else if (strcmp(f->data.modelName, model))
         continue;

      assert(tree_kind(where) == T_ATTR_SPEC);
      tree_t sub = tree_ref(where);

      if (f->decl != NULL && f->decl->tree == sub)
         return f->handle;
      else if (f->decl != NULL)
         jit_msg(NULL, DIAG_FATAL, "foreign subprogram %s/%s already bound "
                 "to %s", obj_lib, model, type_pp(tree_type(f->decl->tree)));

      switch (tree_kind(sub)) {
      case T_FUNC_DECL:
      case T_FUNC_BODY:
         f->decl = &(build_funcDecl(sub)->subpDecl);
         break;
      case T_PROC_DECL:
      case T_PROC_BODY:
         f->decl = &(build_procDecl(sub)->subpDecl);
         break;
      default:
         jit_msg(NULL, DIAG_FATAL, "unsupported foreign subprogram");
      }

      return (f->handle = internal_handle_for(&(f->object)));
   }

   return NULL;
}

////////////////////////////////////////////////////////////////////////////////
// NVC extension: port map actual signal discovery

static bool try_eval_int(tree_t t, c_abstractRegion *region, int64_t *result);

/*
 * Look up a generic declaration's concrete value from ancestor block genmaps.
 * Walks UpperRegion chain to find a block whose genmap provides the value
 * for the given generic declaration (used for for-generate loop variables).
 *
 * A value that is no literal is by other generics: those of the regions
 * around where the instance gives it (an expression of a generate's
 * parameter, of the generics there), those of its own interface where it
 * is a default.  It is evaluated from where the search began: a generic is
 * known by its declaration, not by its name, so all of them are found from
 * there.  The block of a component is no region, and stands between an
 * instance that is bound through one and the region above: its generics
 * are looked up as well.
 */
static bool lookup_generic_value(c_abstractRegion *region, tree_t generic_decl,
                                 int64_t *value)
{
   static int depth = 0;
   if (depth > 100)
      return false;

   rt_model_t *m = vhpi_context()->model;

   for (c_abstractRegion *r = region; r != NULL; r = r->UpperRegion) {
      tree_t blocks[2] = { r->tree, NULL };
      if (blocks[0] == NULL)
         continue;

      if (m != NULL && tree_kind(blocks[0]) == T_BLOCK) {
         rt_scope_t *s = r->scope ?: find_scope(m, blocks[0]);
         rt_scope_t *up = s != NULL ? s->parent : NULL;
         if (up != NULL && up->kind == SCOPE_INSTANCE && up->where != NULL
             && tree_kind(up->where) == T_BLOCK
             && (r->UpperRegion == NULL
                 || up->where != r->UpperRegion->tree))
            blocks[1] = up->where;
      }

      for (int b = 0; b < 2 && blocks[b] != NULL; b++) {
         tree_t block = blocks[b];
         const int ngenerics = tree_generics(block);
         const int ngenmaps = tree_genmaps(block);

         for (int i = 0; i < ngenerics && i < ngenmaps; i++) {
            if (tree_generic(block, i) != generic_decl)
               continue;

            tree_t map = tree_genmap(block, i);
            if (!tree_has_value(map))
               return false;

            tree_t val = tree_value(map);
            if (tree_kind(val) == T_LITERAL && tree_subkind(val) == L_INT) {
               *value = tree_ival(val);
               return true;
            }

            depth++;
            const bool ok = try_eval_int(val, region, value);
            depth--;
            return ok;
         }
      }
   }

   return false;
}

/*
 * Try to evaluate a tree expression to a constant integer.
 * Handles: T_LITERAL, T_REF (constants, generics, enums), T_QUALIFIED,
 *          T_FCALL (basic integer arithmetic: +, -, *, /, mod, rem, **,
 *          negate, abs).
 * Uses the region context to resolve generate loop variables and generics.
 */
static bool try_eval_int(tree_t t, c_abstractRegion *region, int64_t *result)
{
   switch (tree_kind(t)) {
   case T_LITERAL:
      switch (tree_subkind(t)) {
      case L_INT:
         *result = tree_ival(t);
         return true;
      default:
         return false;
      }

   case T_QUALIFIED:
      return try_eval_int(tree_value(t), region, result);

   case T_REF:
      if (tree_has_ref(t)) {
         tree_t decl = tree_ref(t);
         switch (tree_kind(decl)) {
         case T_CONST_DECL:
            if (tree_has_value(decl))
               return try_eval_int(tree_value(decl), region, result);
            return false;
         case T_GENERIC_DECL:
            return lookup_generic_value(region, decl, result);
         case T_ENUM_LIT:
            *result = tree_pos(decl);
            return true;
         case T_ALIAS:
            if (tree_has_value(decl))
               return try_eval_int(tree_value(decl), region, result);
            return false;
         default:
            return false;
         }
      }
      return false;

   case T_FCALL:
      if (!tree_has_ref(t))
         return false;
      {
         const subprogram_kind_t kind = tree_subkind(tree_ref(t));
         const int nparams = tree_params(t);

         if (nparams == 1) {
            // Unary operators
            int64_t a;
            if (!try_eval_int(tree_value(tree_param(t, 0)), region, &a))
               return false;
            switch (kind) {
            case S_NEGATE:   *result = -a; return true;
            case S_IDENTITY: *result = a;  return true;
            case S_ABS:      *result = a < 0 ? -a : a; return true;
            default: return false;
            }
         }
         else if (nparams == 2) {
            // Binary operators
            int64_t a, b;
            if (!try_eval_int(tree_value(tree_param(t, 0)), region, &a))
               return false;
            if (!try_eval_int(tree_value(tree_param(t, 1)), region, &b))
               return false;
            switch (kind) {
            case S_ADD: *result = a + b; return true;
            case S_SUB: *result = a - b; return true;
            case S_MUL: *result = a * b; return true;
            case S_DIV:
               if (b == 0) return false;
               *result = a / b;
               return true;
            case S_MOD:
               // The result of mod has the sign of its right operand
               // (rem, and C's %, that of the left): -1 mod 4 is 3
               if (b == 0) return false;
               *result = a % b;
               if (*result != 0 && (*result < 0) != (b < 0))
                  *result += b;
               return true;
            case S_REM:
               if (b == 0) return false;
               *result = a % b;
               return true;
            case S_EXP:
               {
                  int64_t r = 1;
                  for (int64_t i = 0; i < b; i++)
                     r *= a;
                  *result = r;
                  return true;
               }
            default: return false;
            }
         }
      }
      return false;

   default:
      return false;
   }
}

/*
 * Format a tree expression (actual in a port map) as a VHPI-compatible name.
 * Handles: T_REF, T_ARRAY_REF, T_ARRAY_SLICE, T_RECORD_REF, T_OPEN
 * Uses the region context to resolve generate loop variable expressions.
 * Appends to the text buffer.
 *
 * Returns false if the name as formatted does not say which object is
 * meant: an index or the bounds of a slice that could not be evaluated
 * here are spelled as written, or "?" (a slice: "(slice)"), and two
 * different elements of one array can then be spelled the same.
 */
static bool format_actual_name(text_buf_t *tb, tree_t actual,
                               c_abstractRegion *region)
{
   switch (tree_kind(actual)) {
   case T_REF:
      tb_istr(tb, tree_ident(tree_ref(actual)));
      return true;

   case T_ARRAY_REF:
      {
         bool exact = format_actual_name(tb, tree_value(actual), region);
         tb_cat(tb, "(");
         for (int i = 0; i < tree_params(actual); i++) {
            if (i > 0) tb_cat(tb, ",");
            tree_t p = tree_param(actual, i);
            tree_t v = tree_value(p);
            int64_t ival;
            if (try_eval_int(v, region, &ival))
               tb_printf(tb, "%"PRIi64, ival);
            else {
               (void)format_actual_name(tb, v, region);
               exact = false;
            }
         }
         tb_cat(tb, ")");
         return exact;
      }

   case T_ARRAY_SLICE:
      {
         bool exact = format_actual_name(tb, tree_value(actual), region);
         tree_t r = tree_range(actual, 0);
         const range_kind_t kind = tree_subkind(r);
         int64_t left, right;
         if ((kind == RANGE_TO || kind == RANGE_DOWNTO)
             && try_eval_int(tree_left(r), region, &left)
             && try_eval_int(tree_right(r), region, &right))
            tb_printf(tb, "(%"PRIi64" %s %"PRIi64")", left,
                      kind == RANGE_TO ? "to" : "downto", right);
         else {
            tb_cat(tb, "(slice)");
            exact = false;
         }
         return exact;
      }

   case T_RECORD_REF:
      {
         const bool exact =
            format_actual_name(tb, tree_value(actual), region);
         tb_cat(tb, ".");
         tb_istr(tb, tree_ident(actual));
         return exact;
      }

   case T_OPEN:
      tb_cat(tb, "OPEN");
      return true;

   case T_TYPE_CONV:
   case T_CONV_FUNC:
      return format_actual_name(tb, tree_value(actual), region);

   default:
      tb_cat(tb, "?");
      return false;
   }
}

/*
 * The port that an element of a port map is for, or NULL if it cannot be
 * told.  A conversion on the formal (as in real(p) => s) is looked through.
 */
static tree_t port_map_formal(tree_t block, tree_t map)
{
   if (tree_subkind(map) != P_NAMED)
      return tree_port(block, tree_pos(map));

   tree_t name = tree_name(map);
   switch (tree_kind(name)) {
   case T_TYPE_CONV:
   case T_CONV_FUNC:
      name = tree_value(name);
      break;
   default:
      break;
   }

   tree_t ref = name_to_ref(name);
   if (ref == NULL || !tree_has_ref(ref))
      return NULL;

   return tree_ref(ref);
}

/*
 * NVC extension: get port map actual signal names for a component instance.
 * Format: "formal1=actual1;formal2=actual2;..."
 *
 * Both formal and actual use uppercase VHDL identifiers.
 * For array elements: "AC(0)", for record fields: "REC.FIELD"
 * Open ports are represented as "OPEN".
 * Generate loop variable expressions (e.g., i+1) are evaluated to constants,
 * and so are the bounds of a slice: "V(7 downto 4)".  What cannot be
 * evaluated without running the design is spelled as written, or "?", and a
 * slice with such a bound "(slice)".
 *
 * Returns NULL if the handle is not a component instance or on error.
 * The returned string is statically allocated and overwritten on next call.
 */
DLLEXPORT
const vhpiCharT *nvc_vhpi_get_port_map(vhpiHandleT inst_handle)
{
   vhpi_clear_error();

   c_vhpiObject *obj = from_handle(inst_handle);
   if (obj == NULL) return NULL;

   c_abstractRegion *r = is_abstractRegion(obj);
   if (r == NULL || (obj->kind != vhpiCompInstStmtK
                     && obj->kind != vhpiRootInstK)) {
      vhpi_error(vhpiError, &obj->loc,
                 "nvc_vhpi_get_port_map: not a component instance");
      return NULL;
   }

   tree_t block = r->tree;
   const int nparams = tree_params(block);
   if (nparams == 0) return NULL;

   LOCAL_TEXT_BUF tb = tb_new();

   for (int i = 0; i < nparams; i++) {
      tree_t map = tree_param(block, i);

      // Get formal port name
      tree_t formal = port_map_formal(block, map);

      if (i > 0) tb_cat(tb, ";");
      if (formal != NULL)
         tb_istr(tb, tree_ident(formal));
      else
         tb_cat(tb, "?");
      tb_cat(tb, "=");

      // Get actual signal expression
      if (!tree_has_value(map)) {
         tb_cat(tb, "OPEN");
      }
      else {
         tree_t actual = tree_value(map);
         (void)format_actual_name(tb, actual, r->UpperRegion);
      }
   }

   static char result_buf[4096];
   const char *s = tb_get(tb);
   size_t len = strlen(s);
   if (len >= sizeof(result_buf)) len = sizeof(result_buf) - 1;
   memcpy(result_buf, s, len);
   result_buf[len] = '\0';

   return (const vhpiCharT *)result_buf;
}

/*
 * The declaration named by the prefix of a port map actual, a conversion on
 * the actual looked through, or NULL when it names none here: open, a
 * literal, an expression, an external name.
 */
static tree_t actual_prefix_decl(tree_t actual)
{
   for (;;) {
      switch (tree_kind(actual)) {
      case T_REF:
         return tree_has_ref(actual) ? tree_ref(actual) : NULL;
      case T_ARRAY_REF:
      case T_ARRAY_SLICE:
      case T_RECORD_REF:
      case T_TYPE_CONV:
      case T_CONV_FUNC:
         actual = tree_value(actual);
         break;
      default:
         return NULL;
      }
   }
}

/*
 * Is decl one of the ports or declarations of this region's block?  The
 * elaborated block of a region holds the very declarations that the names
 * in it refer to, so this is a test of identity, not of spelling.  The set
 * is kept: one region may hold a great many instances.
 */
static bool region_declares(c_abstractRegion *r, tree_t decl)
{
   tree_t b = r->tree;
   if (b == NULL || tree_kind(b) != T_BLOCK)
      return false;

   vhpi_context_t *c = vhpi_context();
   if (c->declsets == NULL)
      c->declsets = hash_new(64);

   hset_t *set = hash_get(c->declsets, r);
   if (set == NULL) {
      const int nports = tree_ports(b);
      const int ndecls = tree_decls(b);

      set = hset_new(MAX(nports + ndecls, 16));
      for (int i = 0; i < nports; i++)
         hset_insert(set, tree_port(b, i));
      for (int i = 0; i < ndecls; i++)
         hset_insert(set, tree_decl(b, i));

      hash_put(c->declsets, r, set);
   }

   return hset_contains(set, decl);
}

/*
 * The labels from the root instance down to a region, each after a colon:
 * ":TOP:G(1):U2".
 */
static void format_region_path(text_buf_t *tb, c_abstractRegion *r)
{
   if (r->UpperRegion != NULL)
      format_region_path(tb, r->UpperRegion);

   tb_printf(tb, ":%s", (const char *)vhpi_get_case_name(&(r->object)));
}

/*
 * A name with no slice and no conversion in it, down to a plain reference:
 * the name itself, or NULL.
 */
static tree_t plain_name(tree_t name)
{
   for (tree_t t = name;;) {
      switch (tree_kind(t)) {
      case T_REF:
         return tree_has_ref(t) ? name : NULL;
      case T_ARRAY_REF:
      case T_RECORD_REF:
         t = tree_value(t);
         break;
      default:
         return NULL;
      }
   }
}

/*
 * What a port of a block statement is mapped to, when the whole port is
 * mapped at once to a plain name: that name, or NULL (the port is open,
 * mapped in parts, through a conversion, or to an expression).
 */
static tree_t block_port_actual(tree_t block, tree_t port)
{
   tree_t found = NULL;

   const int nparams = tree_params(block);
   for (int i = 0; i < nparams; i++) {
      tree_t map = tree_param(block, i);
      if (port_map_formal(block, map) != port)
         continue;
      else if (found != NULL)
         return NULL;
      else if (tree_subkind(map) == P_NAMED
               && tree_kind(tree_name(map)) != T_REF)
         return NULL;
      else if (!tree_has_value(map))
         return NULL;

      found = tree_value(map);
   }

   return found != NULL ? plain_name(found) : NULL;
}

/*
 * Append the hierarchical name of the object that an actual, written in
 * the region `from`, stands for: the labels from the root instance down to
 * the region that declares it, each after a colon, then a colon and the
 * name as nvc_vhpi_get_port_map spells it: ":TOP:G(1):FEED(3)".
 *
 * Two kinds of name stand for an object declared elsewhere and are followed
 * to it: an alias, to the name it is an alias of, and a port of a block
 * statement, to what the block's port map connects it to.  Each only where
 * the whole of it is meant and it stands for a plain name.
 *
 * Returns false, with nothing appended, where the net cannot be named this
 * way: the actual is no name (open, an expression), its object is not of
 * the regions around (a signal of a package), or it is an alias or a block
 * port that is not followed.  *exact is cleared where the name is given
 * but does not say which part of the object is meant (format_actual_name).
 *
 * Where the name is all of a port of the entity of an instance, *port and
 * *of are given the port and the region of that instance (else left as
 * they are): the kernel knows what such a port is joined to in turn.
 */
static bool format_net_name(text_buf_t *tb, tree_t actual,
                            c_abstractRegion *from, int depth, bool *exact,
                            tree_t *port, c_abstractRegion **of)
{
   tree_t decl = actual_prefix_decl(actual);
   if (decl == NULL || depth > 16)
      return false;

   for (c_abstractRegion *it = from; it != NULL; it = it->UpperRegion) {
      if (!region_declares(it, decl))
         continue;

      if (tree_kind(decl) == T_ALIAS) {
         if (tree_kind(actual) != T_REF || !tree_has_value(decl))
            return false;

         tree_t name = plain_name(tree_value(decl));
         if (name == NULL)
            return false;

         return format_net_name(tb, name, it, depth + 1, exact, port, of);
      }
      else if (it->object.kind == vhpiBlockStmtK
               && tree_kind(decl) == T_PORT_DECL) {
         if (tree_kind(actual) != T_REF)
            return false;

         tree_t name = block_port_actual(it->tree, decl);
         if (name == NULL)
            return false;

         // Written in the block's header, in sight of the block's generics
         return format_net_name(tb, name, it, depth + 1, exact, port, of);
      }

      tree_t whole = actual;
      while (tree_kind(whole) == T_TYPE_CONV || tree_kind(whole) == T_CONV_FUNC)
         whole = tree_value(whole);

      if (tree_kind(whole) == T_REF && tree_kind(decl) == T_PORT_DECL
          && it->object.kind == vhpiCompInstStmtK) {
         *port = decl;
         *of = it;
      }

      format_region_path(tb, it);
      tb_cat(tb, ":");
      if (!format_actual_name(tb, actual, from))
         *exact = false;
      return true;
   }

   return false;
}

////////////////////////////////////////////////////////////////////////////////
// The net of a port as the kernel has it
//
// A port map is carried out by the code that elaborates the instance, and
// what it joined is then in the model: a nexus of the port's signal and a
// nexus of the signal it is mapped to, one a source of the other.  For a
// port that is mapped whole to a name, the nexus that its first one is
// joined to outside the instance is where the object that the name stands
// for starts, however the name was written: an element at an index that
// only running the design gives, a slice, an alias of a part.  The place in
// the signal, and the number of scalars the port has, say which part of
// which object that is; the name is made from those.

typedef struct {
   rt_signal_t *signal;    // The signal that the part starts in
   int64_t      offset;    // Scalars into that signal
   int64_t      width;     // Scalars in the part
} net_part_t;

typedef struct {
   int64_t left;
   int64_t length;
   bool    downto;
} net_dim_t;

typedef struct {
   net_part_t  part;       // A part of a signal
   tree_t      decl;       // The object that the signal is, or is a part of
   rt_scope_t *top;        // The scope of a composite object, or NULL
   rt_scope_t *owner;      // The scope that declares the object
   bool        own;        // A port whose value is not that of what it is
                           // mapped to (follow_hops)
} net_hop_t;

#define NET_MAX_HOPS 256   // More than a design is deep

#define NET_MAX_DIMS 8

static bool scope_within(rt_scope_t *s, rt_scope_t *outer)
{
   for (; s != NULL; s = s->parent) {
      if (s == outer)
         return true;
   }

   return false;
}

static bool composite_scope(rt_scope_t *s)
{
   return s->kind == SCOPE_ARRAY || s->kind == SCOPE_RECORD;
}

/*
 * Is the port of this element of a port map mapped whole, and to a name?
 * Only then is where the port's first nexus is joined the start of the
 * object that the actual stands for.  A conversion on either side is
 * looked through.  Returns the type of the actual's name, or NULL.
 */
static type_t port_mapped_whole(tree_t map)
{
   if (tree_subkind(map) == P_NAMED) {
      tree_t name = tree_name(map);
      switch (tree_kind(name)) {
      case T_TYPE_CONV:
      case T_CONV_FUNC:
         name = tree_value(name);
         break;
      default:
         break;
      }

      if (tree_kind(name) != T_REF)
         return NULL;   // A part of the port
   }

   if (!tree_has_value(map))
      return NULL;

   tree_t value = tree_value(map);
   switch (tree_kind(value)) {
   case T_TYPE_CONV:
   case T_CONV_FUNC:
      value = tree_value(value);
      break;
   default:
      break;
   }

   switch (tree_kind(value)) {
   case T_REF:
   case T_ARRAY_REF:
   case T_ARRAY_SLICE:
   case T_RECORD_REF:
   case T_EXTERNAL_NAME:
      return tree_type(value);
   default:
      return NULL;   // Open, an expression
   }
}

// Does the port map of a block map this port of it whole, to one name?
static bool block_maps_whole(tree_t block, tree_t port)
{
   int found = 0;

   const int nparams = tree_params(block);
   for (int i = 0; i < nparams; i++) {
      tree_t map = tree_param(block, i);
      if (port_map_formal(block, map) != port)
         continue;
      else if (++found > 1 || port_mapped_whole(map) == NULL)
         return false;
   }

   return found == 1;
}

typedef struct {
   rt_nexus_t *first;      // The first nexus on the other side
   bool        conv;       // The joint is through a conversion
   int64_t     scalars;    // What the conversion is to, on the other side
   int64_t     own;        // What it is of, in the signal of this side
} net_joint_t;

/*
 * One more nexus of a run in a signal: the first of them is kept, and how
 * far the last one reaches.  False if it is of another signal than those
 * before it.  The kernel may list a nexus more than once (it adds one that
 * is split off to a conversion once for each output of the conversion), so
 * a run is measured by what it spans.
 */
static bool span_nexus(rt_nexus_t *n, rt_nexus_t **first, int64_t *end)
{
   if (*first != NULL && n->signal != (*first)->signal)
      return false;
   else if (*first == NULL || n->offset < (*first)->offset)
      *first = n;

   const int64_t to = n->offset / n->size + n->width;
   if (to > *end)
      *end = to;

   return true;
}

/*
 * What a port map joined to this nexus of a port of the block of `scope`,
 * on the side away from the block: a nexus of the signal that the port is
 * mapped to.  False if there is none (the port is open).  Nexuses inside
 * the block that the port is in turn mapped to (the ports of instances in
 * it) are joined in the same way, and are told from the one outside by
 * where their signals are.
 *
 * A port that is mapped through a conversion is joined to all that the
 * conversion is to at once: the first nexus of that, how many scalars it
 * is (a conversion may be between objects of different sizes), and how
 * many scalars of this side's signal the conversion is of.  False if what
 * it is to is not all in one signal (a record).
 */
static bool outer_joint(rt_nexus_t *n, rt_scope_t *scope, net_joint_t *j)
{
   rt_nexus_t *first = NULL, *own = NULL;
   int64_t end = 0, own_end = 0;

   *j = (net_joint_t){};

   // A port that is written: the nexus outside has it for a source, or
   // has the conversion of it
   for (rt_source_t *o = n->outputs; o != NULL; o = o->chain_output) {
      if (o->tag != SOURCE_PORT)
         continue;

      rt_nexus_t *out = o->u.port.output;
      if (out == NULL || scope_within(out->signal->parent, scope))
         continue;

      rt_conv_func_t *cf = o->u.port.conv_func;
      if (cf == NULL) {
         j->first = out;
         return true;
      }
      else if (!span_nexus(out, &first, &end))
         return false;

      for (unsigned i = 0; i < cf->ninputs; i++) {
         rt_nexus_t *in = cf->inputs[i].nexus;
         if (in != NULL && in->signal == n->signal)
            (void)span_nexus(in, &own, &own_end);
      }
   }

   // A port that is only read has the nexus outside for its source, or
   // a conversion of what is outside
   if (first == NULL && n->n_sources > 0) {
      for (rt_source_t *s = &(n->sources); s != NULL; s = s->chain_input) {
         if (s->tag != SOURCE_PORT)
            continue;

         rt_conv_func_t *cf = s->u.port.conv_func;
         if (cf == NULL) {
            rt_nexus_t *in = s->u.port.input;
            if (in != NULL && !scope_within(in->signal->parent, scope)) {
               j->first = in;
               return true;
            }

            continue;
         }

         bool outside = false;
         for (unsigned i = 0; i < cf->ninputs; i++) {
            rt_nexus_t *in = cf->inputs[i].nexus;
            if (in == NULL || scope_within(in->signal->parent, scope))
               continue;
            else if (!span_nexus(in, &first, &end))
               return false;

            outside = true;
         }

         if (!outside)
            continue;

         for (rt_source_t *p = cf->outputs; p != NULL; p = p->chain_output) {
            rt_nexus_t *out = p->u.port.output;
            if (out != NULL && out->signal == n->signal)
               (void)span_nexus(out, &own, &own_end);
         }
      }
   }

   if (first == NULL)
      return false;

   j->first   = first;
   j->conv    = true;
   j->scalars = end - first->offset / first->size;
   j->own     = own != NULL ? own_end - own->offset / own->size : 0;
   return true;
}

/*
 * The same for a run of `width` scalars that starts at a nexus, of a port
 * that is mapped in parts: the first nexus outside, if every nexus of the
 * run is joined outside, plainly, to the next scalars of one signal, in
 * the order of the run.  Parts that are mapped to things apart, or through
 * a conversion, are no part of any signal.
 */
static rt_nexus_t *outer_run(rt_nexus_t *start, int64_t width,
                             rt_scope_t *scope)
{
   rt_nexus_t *first = NULL;
   int64_t done = 0, next = 0;

   for (rt_nexus_t *n = start; n != NULL && done < width; n = n->chain) {
      net_joint_t j;
      if (!outer_joint(n, scope, &j) || j.conv)
         return NULL;

      const int64_t to = j.first->offset / j.first->size;
      if (first == NULL) {
         first = j.first;
         next = to + n->width;
      }
      else if (j.first->signal != first->signal || to != next)
         return NULL;
      else
         next += n->width;

      done += n->width;
   }

   return done == width ? first : NULL;
}

// The nexus of a signal that starts at a scalar of it, if one does
static rt_nexus_t *nexus_at(rt_signal_t *s, int64_t offset)
{
   rt_nexus_t *n = &(s->nexus);
   for (unsigned i = 0; i < s->n_nexus && n != NULL; i++, n = n->chain) {
      if (n->offset / n->size == offset)
         return n;
   }

   return NULL;
}

// The scalars of all the signals below a scope of a composite signal.
// The elements of an array are alike, so one of them is counted.
static int64_t scope_scalars(rt_scope_t *s)
{
   int64_t total = 0;
   for (int i = 0; i < s->signals.count; i++)
      total += signal_width(s->signals.items[i]);

   if (s->kind == SCOPE_ARRAY && s->children.count > 0)
      total += s->children.count * scope_scalars(s->children.items[0]);
   else {
      for (int i = 0; i < s->children.count; i++)
         total += scope_scalars(s->children.items[i]);
   }

   return total;
}

static rt_signal_t *scope_signal(rt_scope_t *s, tree_t where)
{
   for (int i = 0; i < s->signals.count; i++) {
      if (s->signals.items[i]->where == where)
         return s->signals.items[i];
   }

   return NULL;
}

// The type of a field of an object of a record type, with what the object's
// subtype says of it
static type_t record_field_type(type_t type, type_t base, tree_t f)
{
   type_t ft = tree_type(f);
   if (base != type && type_is_unconstrained(ft)) {
      tree_t ec = type_constraint_for_field(type, f);
      if (ec != NULL)
         return tree_type(ec);
   }

   return ft;
}

/*
 * The first of the signals of a composite signal, in the order of its type:
 * the fields of a record are signals and scopes of their own, the elements
 * of an array of records a scope each.
 */
static rt_signal_t *scope_first_signal(rt_scope_t *s, type_t type)
{
   if (s->kind == SCOPE_ARRAY) {
      if (s->children.count > 0)
         return scope_first_signal(s->children.items[0],
                                   type_elem_recur(type));
      else if (s->signals.count > 0)
         return s->signals.items[0];
      else
         return NULL;
   }
   else if (type_is_record(type)) {
      type_t base = type_base_recur(type);
      if (type_fields(base) == 0)
         return NULL;

      tree_t f = type_field(base, 0);
      rt_signal_t *fs = scope_signal(s, f);
      if (fs != NULL)
         return fs;

      rt_scope_t *fc = child_scope(s, f);
      if (fc == NULL)
         return NULL;

      return scope_first_signal(fc, record_field_type(type, base, f));
   }
   else
      return NULL;
}

/*
 * The scalars of a composite signal that come before those of one of its
 * signals, in the order of its type: from the signal up to the scope `top`
 * of the whole object, at a record the fields before, at an array the
 * elements before.  False if the signal is not below that scope.
 */
static bool scope_before(const rt_signal_t *sig, const rt_scope_t *top,
                         int64_t *before)
{
   tree_t where = sig->where;        // What is below, in the scope s
   const rt_scope_t *below = NULL;   // Its scope, NULL for the signal

   for (rt_scope_t *s = sig->parent; s != NULL && composite_scope(s);
        below = s, where = s->where, s = s->parent) {

      if (s->kind == SCOPE_ARRAY) {
         // The one signal of all the elements has nothing before it
         if (below != NULL) {
            int pos = 0;
            while (pos < s->children.count && s->children.items[pos] != below)
               pos++;

            if (pos == s->children.count)
               return false;

            *before += pos * scope_scalars(s->children.items[0]);
         }
      }
      else {
         // The scope of an element of an array of records has the array's
         // declaration for its own
         type_t type = tree_type(s->where);
         if (type_is_array(type))
            type = type_elem_recur(type);

         if (!type_is_record(type))
            return false;

         type_t base = type_base_recur(type);
         const int nfields = type_fields(base);
         int i;
         for (i = 0; i < nfields; i++) {
            tree_t f = type_field(base, i);
            if (f == where)
               break;

            rt_signal_t *fs = scope_signal(s, f);
            rt_scope_t *fc = fs == NULL ? child_scope(s, f) : NULL;
            if (fs != NULL)
               *before += signal_width(fs);
            else if (fc != NULL)
               *before += scope_scalars(fc);
            else
               return false;
         }

         if (i == nfields)
            return false;
      }

      if (s == top)
         return true;
   }

   return false;
}

static bool eval_dim(tree_t r, c_abstractRegion *region, net_dim_t *d)
{
   const range_kind_t kind = tree_subkind(r);
   if (kind != RANGE_TO && kind != RANGE_DOWNTO)
      return false;

   int64_t left, right;
   if (!try_eval_int(tree_left(r), region, &left)
       || !try_eval_int(tree_right(r), region, &right))
      return false;

   d->left   = left;
   d->downto = (kind == RANGE_DOWNTO);
   d->length = d->downto ? left - right + 1 : right - left + 1;
   if (d->length < 0)
      d->length = 0;

   return true;
}

static int64_t dim_index(const net_dim_t *d, int64_t pos)
{
   return d->downto ? d->left - pos : d->left + pos;
}

/*
 * The bounds that an object of an array type has at run time, where its
 * type does not have them constant: an unconstrained port has those of its
 * actual, and a bound may be by a constant that only running the design
 * gives.  The variable of such a signal holds them after the signal.  It
 * is a variable of the unit that declares the signal: the region's, for
 * what the region itself declares, and that of an instance of a package
 * (`pack`) for the signals of the instance.  False for an object whose
 * bounds are in its type, and where the variable is not found.
 */
static bool object_dims(c_abstractRegion *region, tree_t decl, tree_t pack,
                        net_dim_t *dims)
{
   type_t type = tree_type(decl);
   if (region == NULL || !type_is_array(type) || type_const_bounds(type))
      return false;

   const int ndims = dimension_of(type);
   if (ndims > NET_MAX_DIMS)
      return false;

   // Where the variable of such a signal has its bounds, a left and a
   // length for each dimension
   const jit_layout_t *l = signal_layout_of(type);
   const layout_part_t *bp = NULL;
   for (int i = 0; l != NULL && i < l->nparts; i++) {
      if (l->parts[i].class == LC_BOUNDS)
         bp = &(l->parts[i]);
   }

   if (bp == NULL || bp->repeat != ndims * 2)
      return false;

   rt_model_t *m = vhpi_context()->model;
   rt_scope_t *scope = region->scope ?: find_scope(m, region->tree);
   if (scope == NULL || scope->privdata == MPTR_INVALID
       || *mptr_get(scope->privdata) == NULL)
      return false;

   jit_t *j = vhpi_context()->jit;
   jit_handle_t handle;
   if (pack != NULL)
      handle = jit_lazy_compile(j, ident_prefix(scope->name,
                                                tree_ident(pack), '.'));
   else if (!region_declares(region, decl))
      return false;
   else {
      if (region->handle == JIT_HANDLE_INVALID)
         region->handle = jit_lazy_compile(j, scope->name);

      handle = region->handle;
   }

   if (handle == JIT_HANDLE_INVALID)
      return false;

   void *base = jit_try_get_frame_var(j, handle, tree_ident(decl));
   if (base == NULL)
      return false;

   const ffi_dim_t *bounds = base + bp->offset;
   for (int i = 0; i < ndims; i++) {
      const int64_t left = bounds[i].left;
      const int64_t right = ffi_array_right(left, bounds[i].length);

      dims[i].left   = left;
      dims[i].downto = ffi_array_dir(bounds[i].length) == RANGE_DOWNTO;
      dims[i].length = dims[i].downto ? left - right + 1 : right - left + 1;
      if (dims[i].length < 0)
         dims[i].length = 0;
   }

   return true;
}

/*
 * The bounds of the dimensions of an array type: those in `known` (of an
 * object of the type, at run time), or evaluated in a region.  Returns the
 * number of dimensions, -1 where the bounds cannot be told.
 */
static int array_dims(type_t type, c_abstractRegion *region,
                      const net_dim_t *known, net_dim_t *dims)
{
   const int ndims = dimension_of(type);
   if (ndims > NET_MAX_DIMS)
      return -1;

   if (known != NULL) {
      for (int i = 0; i < ndims; i++)
         dims[i] = known[i];
      return ndims;
   }
   else if (type_is_unconstrained(type))
      return -1;

   for (int i = 0; i < ndims; i++) {
      if (!eval_dim(range_of(type, i), region, &dims[i]))
         return -1;
   }

   return ndims;
}

/*
 * The number of scalars in an object of a type, where its bounds can be
 * told (array_dims: `known` is for the type itself, not for the types of
 * its elements); -1 where they cannot.
 */
static int64_t type_scalars(type_t type, c_abstractRegion *region,
                            const net_dim_t *known)
{
   if (type_is_array(type)) {
      net_dim_t dims[NET_MAX_DIMS];
      const int ndims = array_dims(type, region, known, dims);
      if (ndims < 0)
         return -1;

      int64_t total = 1;
      for (int i = 0; i < ndims; i++)
         total *= dims[i].length;

      const int64_t each = type_scalars(type_elem(type), region, NULL);
      return each < 0 ? -1 : total * each;
   }
   else if (type_is_record(type)) {
      type_t base = type_base_recur(type);
      int64_t total = 0;
      const int nfields = type_fields(base);
      for (int i = 0; i < nfields; i++) {
         tree_t f = type_field(base, i);
         const int64_t each =
            type_scalars(record_field_type(type, base, f), region, NULL);
         if (each < 0)
            return -1;
         total += each;
      }
      return total;
   }
   else if (type_is_scalar(type))
      return 1;
   else
      return -1;
}

/*
 * Append the indices of the element at a place among those of an array,
 * the leftmost first and the last dimension running fastest: "(2)",
 * "(1,0)".  Indices are numbers, of an enumeration the positions, as the
 * names of nvc_vhpi_get_port_map have them.
 */
static bool format_indices(text_buf_t *tb, type_t type, int64_t pos,
                           c_abstractRegion *region, const net_dim_t *known)
{
   net_dim_t dims[NET_MAX_DIMS];
   const int ndims = array_dims(type, region, known, dims);
   if (ndims < 0)
      return false;

   int64_t stride = 1;
   for (int i = 0; i < ndims; i++)
      stride *= dims[i].length;

   if (pos < 0 || pos >= stride)
      return false;

   tb_append(tb, '(');
   for (int i = 0; i < ndims; i++) {
      stride /= dims[i].length;
      if (i > 0)
         tb_append(tb, ',');
      tb_printf(tb, "%"PRIi64, dim_index(&dims[i], pos / stride));
      pos %= stride;
   }
   tb_append(tb, ')');
   return true;
}

// Append the slice of an array of one dimension that is `count` elements
// from the place `pos`: "(7 downto 4)"
static bool format_slice(text_buf_t *tb, type_t type, int64_t pos,
                         int64_t count, c_abstractRegion *region,
                         const net_dim_t *known)
{
   net_dim_t d[NET_MAX_DIMS];
   if (array_dims(type, region, known, d) != 1
       || pos < 0 || count < 1 || pos + count > d[0].length)
      return false;

   tb_printf(tb, "(%"PRIi64" %s %"PRIi64")", dim_index(&d[0], pos),
             d[0].downto ? "downto" : "to", dim_index(&d[0], pos + count - 1));
   return true;
}

/*
 * Append what selects the part of `width` scalars at `off` of an object of
 * an array type whose elements are scalars or such arrays: nothing for the
 * whole of it, "(3)", "(1)(2)", "(7 downto 4)".  False where there is no
 * name for the part or the bounds of the type cannot be told.
 *
 * `want` is the type of the actual that the part is.  All the scalars of
 * an array of one element are the array and are its element: the part is
 * the one of the actual's type.  `known` is as for array_dims.
 */
static bool format_part(text_buf_t *tb, type_t type, int64_t off,
                        int64_t width, c_abstractRegion *region, type_t want,
                        const net_dim_t *known)
{
   const int64_t total = type_scalars(type, region, known);
   if (total < 0 || off < 0 || width <= 0 || off + width > total)
      return false;

   const bool whole = (off == 0 && width == total);
   if (!type_is_array(type))
      return whole;
   else if (whole && type_eq(type, want))
      return true;

   type_t elem = type_elem(type);
   const int64_t each = type_scalars(elem, region, NULL);
   if (each <= 0)
      return false;

   const int64_t pos = off / each, rem = off % each;
   if (rem + width <= each) {
      // Inside one element
      return format_indices(tb, type, pos, region, known)
         && format_part(tb, elem, rem, width, region, want, NULL);
   }
   else if (whole)
      return true;
   else if (rem == 0 && width % each == 0) {
      // A run of whole elements
      return format_slice(tb, type, pos, width / each, region, known);
   }
   else
      return false;
}

/*
 * The part of a signal.  The places in it are the kernel's and the bounds
 * are told here from the type: if the two do not agree on how many scalars
 * the signal has, there is no name for the part.
 */
static bool format_signal_part(text_buf_t *tb, rt_signal_t *s, type_t type,
                               int64_t off, int64_t width,
                               c_abstractRegion *region, type_t want,
                               const net_dim_t *known)
{
   return type_scalars(type, region, known) == signal_width(s)
      && format_part(tb, type, off, width, region, want, known);
}

/*
 * The same for an object that has a scope: a record, whose fields are
 * signals and scopes below it, or an array of those, whose elements are
 * scopes below it, all its dimensions and those of arrays in arrays in one
 * row.  Appends ".F", "(2)", "(2).F(3)", "(1 to 2)".
 */
static bool format_scope_part(text_buf_t *tb, rt_scope_t *s, type_t type,
                              int64_t off, int64_t width,
                              c_abstractRegion *region, type_t want,
                              const net_dim_t *known)
{
   const int64_t total = scope_scalars(s);
   if (off < 0 || width <= 0 || off + width > total)
      return false;

   const bool whole = (off == 0 && width == total);
   if (whole && type_eq(type, want))
      return true;

   if (s->kind == SCOPE_ARRAY && s->children.count == 0) {
      // One signal for all the elements, and a scope for its resolution
      return s->signals.count == 1
         && format_signal_part(tb, s->signals.items[0], type, off, width,
                               region, want, known);
   }
   else if (s->kind == SCOPE_ARRAY) {
      const int64_t each = scope_scalars(s->children.items[0]);
      if (each <= 0 || !type_is_array(type))
         return false;

      const int64_t pos = off / each, rem = off % each;
      if (rem + width <= each) {
         // Inside one element: its indices, at each level of an array of
         // arrays
         type_t t = type;
         int64_t at = pos, inner = s->children.count;
         for (const net_dim_t *k = known; type_is_array(t);
              t = type_elem(t), k = NULL) {
            net_dim_t dims[NET_MAX_DIMS];
            const int ndims = array_dims(t, region, k, dims);
            if (ndims < 0)
               return false;

            int64_t count = 1;
            for (int d = 0; d < ndims; d++)
               count *= dims[d].length;

            if (count <= 0 || inner % count != 0)
               return false;

            inner /= count;
            if (!format_indices(tb, t, at / inner, region, k))
               return false;

            at %= inner;
         }

         return inner == 1
            && format_scope_part(tb, s->children.items[pos], t, rem, width,
                                 region, want, NULL);
      }
      else if (whole)
         return true;
      else if (rem == 0 && width % each == 0
               && !type_is_array(type_elem(type))) {
         // A run of whole elements
         return format_slice(tb, type, pos, width / each, region, known);
      }
      else
         return false;
   }
   else if (type_is_record(type)) {
      type_t base = type_base_recur(type);
      int64_t before = 0;
      const int nfields = type_fields(base);
      for (int i = 0; i < nfields; i++) {
         tree_t f = type_field(base, i);
         type_t ft = record_field_type(type, base, f);
         rt_signal_t *fs = scope_signal(s, f);
         rt_scope_t *fc = fs == NULL ? child_scope(s, f) : NULL;
         if (fs == NULL && fc == NULL)
            return false;

         const int64_t each =
            fs != NULL ? signal_width(fs) : scope_scalars(fc);
         if (off >= before + each) {
            before += each;
            continue;
         }
         else if (off - before + width > each)
            return whole;   // More than one field: all of them, or no name

         tb_append(tb, '.');
         tb_istr(tb, tree_ident(f));

         if (fs != NULL)
            return format_signal_part(tb, fs, ft, off - before, width, region,
                                      want, NULL);
         else
            return format_scope_part(tb, fc, ft, off - before, width, region,
                                     want, NULL);
      }

      return false;
   }
   else
      return false;
}

// What the block of an instance scope is of: T_ARCH for an instance of an
// entity, T_BLOCK for a block statement, T_COMPONENT for the block of a
// component that an entity is bound to, T_LAST_TREE_KIND if it has no ports
static tree_kind_t scope_block_kind(rt_scope_t *s)
{
   if (s->kind != SCOPE_INSTANCE || s->where == NULL
       || tree_kind(s->where) != T_BLOCK || tree_decls(s->where) == 0)
      return T_LAST_TREE_KIND;

   tree_t h = tree_decl(s->where, 0);
   if (tree_kind(h) != T_HIER)
      return T_LAST_TREE_KIND;

   switch (tree_subkind(h)) {
   case T_BLOCK:
   case T_COMPONENT:
   case T_ARCH:
      return tree_subkind(h);
   default:
      return T_LAST_TREE_KIND;
   }
}

/*
 * Is what is on this port of the block of a scope on the net of what the
 * block's port map connects the port to?  It is: a port of a block
 * statement, of the block of a component and of an entity is the same wire
 * as what it is mapped to, whatever its mode (a switch does not know of
 * modes; in Verilog a port and what it is connected to are one net).
 */
static bool scope_port_passes(rt_scope_t *s, tree_t port)
{
   if (scope_block_kind(s) == T_LAST_TREE_KIND)
      return false;

   switch (tree_subkind(port)) {
   case PORT_INOUT:
   case PORT_IN:
   case PORT_OUT:
   case PORT_BUFFER:
      return true;
   default:
      return false;
   }
}

/*
 * Has a port a value of its own, that is not the value of what it is
 * mapped to?  A port of mode inout or in that the kernel joined plainly has
 * the effective value of its actual, so it shows what is on the net of the
 * signal outside.  A port of mode out or buffer has the value that its own
 * sources give; one that is mapped through a conversion gives the signal
 * outside its value whether anything drives it or not; and the kernel takes
 * nothing across a joint between scalars of different sizes (a port of one
 * kind of logic on a signal of another, which nvc accepts for what a
 * Verilog design is made into).  Such a port is a member of a net of
 * switches beside the net's signal: the net solver gives it the value of
 * the rest of the net, and counts what drives it (nvc_vhpi_stitch_net).
 */
static int stitch_type_code(type_t type);

// Does a conversion in a port map leave what is on the wire as it is?  A
// type conversion does (between closely related types, element by
// element), and so do the functions of the sv2vhdl library between its
// kinds of logic and std_logic, which the net solver's own tables agree
// with.  Any other function is the designer's: it may invert, or shift a
// level, or know values that the solver does not
static bool conv_is_wire(tree_t conv)
{
   switch (tree_kind(conv)) {
   case T_TYPE_CONV:
      return true;
   case T_CONV_FUNC:
      {
         if (!tree_has_ref(conv))
            return false;

         tree_t decl = tree_ref(conv);
         if (!is_subprogram(decl) || !tree_has_ident2(decl))
            return false;

         const char *mangled = istr(tree_ident2(decl));
         const char *simple = istr(tree_ident(decl));
         return strncmp(mangled, "SV2VHDL.LOGIC3D", 15) == 0
            && (strncmp(simple, "TO_STD_LOGIC", 12) == 0
                || strncmp(simple, "TO_LOGIC3D", 10) == 0);
      }
   default:
      return false;
   }
}

/*
 * Is a port that its block maps whole, through conversions, one wire with
 * what it is mapped to, for a net of switches?  It is if each conversion
 * in its port map leaves what is on the wire as it is (conv_is_wire) and
 * what the port is mapped to is of a kind of logic that the net solver
 * has values of.  Else the port is where such a net ends: the signal
 * outside has the port's value through the conversion as that of a source,
 * and the port the signal's as its effective value, as the language has
 * it.
 */
static bool port_conv_is_wire(rt_scope_t *owner, tree_t port,
                              const rt_nexus_t *out)
{
   if (out->signal == NULL || out->signal->where == NULL
       || stitch_type_code(tree_type(out->signal->where)) < 0)
      return false;

   tree_t block = owner->where;
   const int nparams = tree_params(block);
   for (int i = 0; i < nparams; i++) {
      tree_t map = tree_param(block, i);
      tree_t formal = port_map_formal(block, map);
      if (formal == NULL || tree_ident(formal) != tree_ident(port))
         continue;
      else if (port_mapped_whole(map) == NULL)
         return false;

      if (tree_subkind(map) == P_NAMED) {
         tree_t name = tree_name(map);
         const tree_kind_t kind = tree_kind(name);
         if ((kind == T_TYPE_CONV || kind == T_CONV_FUNC)
             && !conv_is_wire(name))
            return false;
      }

      tree_t value = tree_value(map);
      const tree_kind_t kind = tree_kind(value);
      if ((kind == T_TYPE_CONV || kind == T_CONV_FUNC)
          && !conv_is_wire(value))
         return false;

      return true;
   }

   return false;
}

static bool port_has_own_value(tree_t port, bool plain, bool same_size)
{
   return !plain || !same_size
      || (tree_subkind(port) != PORT_INOUT && tree_subkind(port) != PORT_IN);
}

/*
 * What the kernel joined a port of an instance to, and what that is joined
 * to in turn, outwards: at each hop the signal that the part starts in, the
 * scalar of it and the scalars the part has; with it the object that the
 * signal is, or is a part of: its declaration, the scope of a composite
 * object (NULL for a signal that is all of the object) and the scope that
 * declares it.  The first hop is what the port map of the instance names,
 * the last one the net: the object that is a port of nothing, or a port
 * that what is on it does not go through as one.
 *
 * The port is mapped whole to a name (port_mapped_whole), so where its
 * first nexus is joined is where what it is mapped to starts; through a
 * conversion that is of all of a port of one signal, all that the
 * conversion is to.
 *
 * `by_type` says that the net is one that is resolved by its type: such a
 * net has nothing on its signals (its ends are joined by generated VHDL),
 * so it goes through any conversion of a whole port.  A net of switches
 * has its value on its signals, and goes through the conversions in a
 * port map (of a module, a component or a block statement) only where
 * they leave what is on the wire as it is (port_conv_is_wire).
 *
 * A port (of a block statement, of the block of a component, of an entity)
 * is followed to what its block's port map connects it to.  Where the
 * block maps the port whole, a part of it is where the first nexus of its
 * signal is joined, as far in as the part is into the signal (all of the
 * port, through a conversion of all of it).  The nexus that the part itself
 * starts at is not asked: one that is split off after a conversion inside
 * the block has read the port keeps the conversion's outputs only.  Where
 * the block maps the port in parts, a part within one signal is followed
 * if what it is joined to follow each other outside (outer_run), and there
 * each nexus has to be asked.  Where the part does not go through as one
 * (the port is open, or mapped in parts to things apart, or through a
 * conversion of a part) it ends there, and the port is the object.
 *
 * A hop is marked `own` if it is a port that has a value of its own
 * (port_has_own_value), or comes after one on the way out: a net of
 * switches has such ports for members.
 *
 * Returns the number of hops, at most `max` of which are kept: the last
 * one always, and the first ones.  None if the port has no signal of its
 * own (a port that is only read may be the very signal it is mapped to) or
 * is not joined to a part of one signal outside the instance (it is open,
 * or mapped through a conversion to a record).
 *
 * follow_hops is the way outwards from a part of a signal, which is the
 * first hop; port_joined_hops starts it from what a pin's port is joined
 * to, port_object_hops from a port of a module itself.
 */
static int follow_hops(net_part_t part, bool by_type, net_hop_t *hops, int max)
{
   // Every hop is to a scope further out
   int nhops = 0;
   bool own = false;
   for (int count = 0; count < 1000; count++) {
      // The object that the signal is (a part of), and what declares it
      rt_scope_t *top = NULL, *owner = part.signal->parent;
      tree_t decl = part.signal->where;
      for (; owner != NULL && composite_scope(owner); owner = owner->parent) {
         top = owner;
         decl = owner->where;
      }

      if (owner == NULL || decl == NULL)
         return 0;

      if (nhops == max)
         nhops--;   // The last one is the net

      hops[nhops++] = (net_hop_t){ part, decl, top, owner, own };

      if (tree_kind(decl) != T_PORT_DECL || !scope_port_passes(owner, decl))
         return nhops;

      // On through the block's port map, if the part goes through as one
      const int64_t in_signal = signal_width(part.signal);
      rt_nexus_t *out = NULL;
      int64_t skip = 0, width = part.width;
      bool plain = true;

      // The port map of a pin that is bound through a component is the
      // pin's own, on the block of the component: a conversion in it is no
      // obstacle, as in the port map of a pin that is an instance of its
      // entity (port_joined_hops), and the port is no object of its own
      const bool pin_map =
         nhops == 1 && scope_block_kind(owner) == T_COMPONENT;

      if (block_maps_whole(owner->where, decl)) {
         net_joint_t h;
         const bool joined = outer_joint(&(part.signal->nexus), owner, &h);
         if (joined && !h.conv) {
            out = h.first;
            skip = part.offset;
         }
         else if (joined && top == NULL && part.offset == 0
                  && part.width == in_signal && h.own == in_signal
                  && (by_type || pin_map
                      || port_conv_is_wire(owner, decl, h.first))) {
            out = h.first;
            width = h.scalars;
            plain = false;
         }
      }
      else if (part.offset + part.width <= in_signal) {
         rt_nexus_t *start = nexus_at(part.signal, part.offset);
         if (start != NULL)
            out = outer_run(start, part.width, owner);
      }

      if (out == NULL)
         return nhops;   // The part ends at the block's port

      // The port that is left, and every port after one such
      own = own || (!(pin_map && !plain)
                    && port_has_own_value(decl, plain,
                                          out->size == part.signal->nexus.size));
      hops[nhops - 1].own = own;

      part.signal = out->signal;
      part.offset = out->offset / out->size + skip;
      part.width  = width;
   }

   return 0;
}

// All of a port of an instance: its first signal, and (the result) how
// many scalars it has; *one_signal says whether the port is one signal.
// NULL if the port has no signal of its own.
static rt_signal_t *port_object(c_abstractRegion *r, tree_t port,
                                int64_t *width, bool *one_signal)
{
   rt_model_t *m = vhpi_context()->model;
   if (m == NULL || r->tree == NULL || tree_kind(r->tree) != T_BLOCK)
      return NULL;

   rt_scope_t *inst = r->scope ?: find_scope(m, r->tree);
   if (inst == NULL)
      return NULL;

   rt_signal_t *first = scope_signal(inst, port);
   *one_signal = (first != NULL);
   if (*one_signal)
      *width = signal_width(first);
   else {
      rt_scope_t *sub = child_scope(inst, port);
      if (sub == NULL || !composite_scope(sub))
         return NULL;

      first = scope_first_signal(sub, tree_type(port));
      *width = scope_scalars(sub);
   }

   return *width > 0 ? first : NULL;
}

// The hops of a pin: from what the kernel joined its port to
static int port_joined_hops(c_abstractRegion *r, tree_t port, bool by_type,
                            net_hop_t *hops, int max)
{
   // The port's own first signal, and how many scalars the port has
   net_part_t part = {};
   bool one_signal;
   rt_signal_t *first = port_object(r, port, &(part.width), &one_signal);
   if (first == NULL)
      return 0;

   rt_scope_t *inst = first->parent;
   while (inst != NULL && composite_scope(inst))
      inst = inst->parent;

   net_joint_t j;
   if (inst == NULL || !outer_joint(&(first->nexus), inst, &j))
      return 0;
   else if (j.conv) {
      if (!one_signal || j.own != part.width)
         return 0;

      part.width = j.scalars;
   }

   part.signal = j.first->signal;
   part.offset = j.first->offset / j.first->size;

   return follow_hops(part, by_type, hops, max);
}

/*
 * The hops of what is on all of a port of the module that an instance is
 * in (`r` is the region of that module's instance): the port itself is the
 * first of them.  For a pin of which nvc knows by its port map's actual
 * alone that it is on that port: the kernel has no joint for the pin (it
 * is behind a conversion to a record, say), but it has for the port.
 */
static int port_object_hops(c_abstractRegion *r, tree_t port, bool by_type,
                            net_hop_t *hops, int max)
{
   net_part_t part = {};
   bool one_signal;
   part.signal = port_object(r, port, &(part.width), &one_signal);
   if (part.signal == NULL)
      return 0;

   return follow_hops(part, by_type, hops, max);
}

// The package, or the instance of one, among the declarations of a block
// that declares this
static tree_t block_package_of(tree_t block, tree_t decl)
{
   const int ndecls = tree_decls(block);
   for (int i = 0; i < ndecls; i++) {
      tree_t d = tree_decl(block, i);
      if (tree_kind(d) != T_PACKAGE && tree_kind(d) != T_PACK_INST)
         continue;

      const int n = tree_decls(d);
      for (int j = 0; j < n; j++) {
         if (tree_decl(d, j) == decl)
            return d;
      }
   }

   return NULL;
}

// The region, among those around an instance, whose block a scope is of
static c_abstractRegion *region_around(c_abstractRegion *r, rt_scope_t *scope)
{
   rt_model_t *m = vhpi_context()->model;

   for (c_abstractRegion *it = r->UpperRegion; it != NULL;
        it = it->UpperRegion) {
      if (it->tree == NULL || tree_kind(it->tree) != T_BLOCK)
         continue;
      else if ((it->scope ?: find_scope(m, it->tree)) == scope)
         return it;
   }

   return NULL;
}

/*
 * The net that a port of an instance is on, as the kernel has it: appends
 * the labels from the root instance down to the region that declares the
 * object, each after a colon, then a colon, the object's name and what
 * selects the part of it that the port is mapped to, as format_net_name
 * does (":TOP:G(1):FEED(3)"), and a slice as "(7 downto 4)".
 *
 * A signal of an instance of a package that a region declares is named
 * below that region, by the instance: ":TOP:U1:PI:BUS(2)".  A signal of a
 * package of a library is in no region: it is named by its package, after
 * an "@" as VHPI names such objects ("@WORK:PKG:BUS(2)"), and so is one net
 * from wherever it is used.
 *
 * This names one hop of what the port is joined to (port_joined_hops).
 * Returns false, with nothing appended, if the object is neither of the
 * regions around the instance nor of a package, or if there is no name for
 * the part.  `want` is the type of the actual as it is written
 * (port_mapped_whole).  If span is not NULL it is given the object (as a
 * number), the place of the part in it and its width, in scalars.
 */
static bool format_hop(text_buf_t *tb, c_abstractRegion *r,
                       const net_hop_t *hop, type_t want, uint64_t span[3])
{
   const net_part_t part = hop->part;
   tree_t decl = hop->decl;
   rt_scope_t *top = hop->top, *owner = hop->owner;

   const size_t start = tb_len(tb);

   c_abstractRegion *it = region_around(r, owner);
   tree_t pack = NULL;
   if (it != NULL) {
      format_region_path(tb, it);

      // The signals of an instance of a package are among those of the
      // region that instantiates it
      if (!region_declares(it, decl))
         pack = block_package_of(it->tree, decl);

      if (pack != NULL) {
         tb_append(tb, ':');
         tb_istr(tb, tree_ident(pack));
      }
   }
   else if (owner->kind == SCOPE_PACKAGE) {
      tb_append(tb, '@');
      for (const char *p = istr(owner->name); *p != '\0'; p++)
         tb_append(tb, *p == '.' ? ':' : *p);
   }
   else
      return false;

   tb_append(tb, ':');
   tb_istr(tb, tree_ident(decl));

   // The bounds of the object, where its type does not have them
   net_dim_t dims[NET_MAX_DIMS];
   const net_dim_t *known = object_dims(it, decl, pack, dims) ? dims : NULL;

   type_t type = tree_type(decl);
   int64_t before = 0;
   bool ok;
   if (top == NULL)
      ok = format_signal_part(tb, part.signal, type, part.offset, part.width,
                              it, want, known);
   else
      ok = scope_before(part.signal, top, &before)
         && format_scope_part(tb, top, type, before + part.offset,
                              part.width, it, want, known);

   if (!ok) {
      tb_trim(tb, start);
      return false;
   }

   if (span != NULL) {
      span[0] = (uintptr_t)(top != NULL ? (void *)top : (void *)part.signal);
      span[1] = before + part.offset;
      span[2] = part.width;
   }

   return true;
}

/*
 * The net that a port of an instance is on, as the kernel has it: the name
 * of the last hop of what the port is joined to.  Returns false, with
 * nothing appended, if the kernel joined the port to nothing or the net has
 * no name (format_hop).
 *
 * If `inner` is not NULL it is given the names of the hops before the net,
 * the one that the port map of the instance names first, with NET_NAME_SEP between
 * them: the ports that the net is reached through, each a name that other
 * pins may have for the same net.  A hop without a name is left out.
 */
// Between the names of a list: the unit separator, which no name has (an
// extended identifier may have any graphic character in it)
#define NET_NAME_SEP '\x1f'

// Among the names of a list: the net is a port of a module (format_hops)
#define NET_ENDS_AT_PORT "!"

static bool format_hops(text_buf_t *tb, c_abstractRegion *r,
                        const net_hop_t *hops, int nhops, type_t want,
                        uint64_t span[3], text_buf_t *inner)
{
   if (nhops == 0 || !format_hop(tb, r, &(hops[nhops - 1]), want, span))
      return false;

   for (int i = 0; inner != NULL && i < nhops - 1; i++) {
      const size_t at = tb_len(inner);
      if (at > 0)
         tb_append(inner, NET_NAME_SEP);

      if (!format_hop(inner, r, &(hops[i]), want, NULL))
         tb_trim(inner, at);
   }

   // The net is a port of a module (it is open, or mapped in parts to
   // things apart, or through a conversion that is not known to leave the
   // wire as it is): what the port is mapped to is another net.  That is
   // said by a last name that is none
   const net_hop_t *last = &(hops[nhops - 1]);
   if (inner != NULL && tree_kind(last->decl) == T_PORT_DECL
       && scope_block_kind(last->owner) == T_ARCH
       && last->owner->parent != NULL
       && last->owner->parent->kind != SCOPE_ROOT) {
      if (tb_len(inner) > 0)
         tb_append(inner, NET_NAME_SEP);
      tb_cat(inner, NET_ENDS_AT_PORT);
   }

   return true;
}

static void append_type_attrs(text_buf_t *tb, type_t type);

/*
 * Is the net of this port of an instance resolved by its type?  It is if
 * the type of the port's 'driver has a RESOLUTION attribute: the resolver
 * plugin takes the pin for an end of such a net then, and what the pin
 * says and hears is in its 'driver and 'other.
 */
static bool port_resolved_by_type(tree_t block, tree_t port)
{
   const int ndecls = tree_decls(block);
   for (int i = 0; i < ndecls; i++) {
      tree_t d = tree_decl(block, i);
      if (tree_kind(d) != T_IMPLICIT_SIGNAL
          || tree_subkind(d) != IMPLICIT_DRIVER || !tree_has_value(d))
         continue;

      tree_t val = tree_value(d);
      if (tree_kind(val) != T_REF || !tree_has_ref(val)
          || tree_ident(tree_ref(val)) != tree_ident(port))
         continue;

      // The attributes of the type and of what it is a subtype of, as
      // nvc_vhpi_get_driver_type_attrs gives them
      LOCAL_TEXT_BUF tb = tb_new();
      type_t t = tree_type(d);
      for (int depth = 0; t != NULL && depth < 16; depth++) {
         append_type_attrs(tb, t);
         if (type_kind(t) == T_SUBTYPE)
            t = type_base(t);
         else
            break;
      }

      return strstr(tb_get(tb), "RESOLUTION=") != NULL;
   }

   return false;
}

static bool format_kernel_net(text_buf_t *tb, c_abstractRegion *r,
                              tree_t port, type_t want, uint64_t span[3],
                              text_buf_t *inner)
{
   net_hop_t hops[NET_MAX_HOPS];
   const int nhops =
      port_joined_hops(r, port, port_resolved_by_type(r->tree, port),
                       hops, NET_MAX_HOPS);

   return format_hops(tb, r, hops, nhops, want, span, inner);
}

/*
 * The same for a pin of the instance `r` that nvc can only name from its
 * port map's actual, where that is all of the port `on` of the module that
 * the instance is in (`of`, the region of the module's instance): the net
 * that the kernel reaches from that port.  False, with nothing appended, if
 * the port is where the net ends (the name from the actual is the net's
 * then), or the net has no name.  `inner` is given the port itself first.
 */
static bool format_port_net(text_buf_t *tb, c_abstractRegion *r, tree_t pin,
                            c_abstractRegion *of, tree_t on, type_t want,
                            uint64_t span[3], text_buf_t *inner)
{
   net_hop_t hops[NET_MAX_HOPS];
   const int nhops =
      port_object_hops(of, on, port_resolved_by_type(r->tree, pin),
                       hops, NET_MAX_HOPS);
   if (nhops < 2)
      return false;

   return format_hops(tb, r, hops, nhops, want ?: tree_type(on), span, inner);
}

typedef enum {
   PORT_NETS,     // The nets of the ports (nvc_vhpi_get_port_map_nets)
   PORT_SPANS,    // Where in its object each net is (.._get_port_map_spans)
   PORT_HOPS,     // What each net is reached through (.._get_port_map_hops)
} port_nets_t;

// Is a name one of those of a list (format_hops)?
static bool name_in_list(const char *name, const char *list)
{
   const size_t len = strlen(name);
   for (const char *p = list; *p != '\0'; ) {
      const char *end = strchrnul(p, NET_NAME_SEP);
      if ((size_t)(end - p) == len && strncmp(p, name, len) == 0)
         return true;   // ("!" is no name: every name begins with ':' or '@')

      p = *end == NET_NAME_SEP ? end + 1 : end;
   }

   return false;
}

/*
 * The nets of the ports of an instance, or what else of them is asked for:
 * where in its object each net is that the kernel's joints name, or the
 * names of what such a net is reached through.
 */
static const vhpiCharT *port_map_nets(vhpiHandleT inst_handle,
                                      port_nets_t what, const char *who)
{
   vhpi_clear_error();

   c_vhpiObject *obj = from_handle(inst_handle);
   if (obj == NULL) return NULL;

   c_abstractRegion *r = is_abstractRegion(obj);
   if (r == NULL || (obj->kind != vhpiCompInstStmtK
                     && obj->kind != vhpiRootInstK)) {
      vhpi_error(vhpiError, &obj->loc, "%s: not a component instance", who);
      return NULL;
   }

   tree_t block = r->tree;
   const int nparams = tree_params(block);
   if (nparams == 0) return NULL;

   static text_buf_t *tb = NULL;
   if (tb == NULL)
      tb = tb_new();
   else
      tb_rewind(tb);

   static int check = -1;
   if (check == -1)
      check = getenv("NVC_PORT_NETS_CHECK") != NULL;

   for (int i = 0; i < nparams; i++) {
      tree_t map = tree_param(block, i);
      tree_t formal = port_map_formal(block, map);

      if (i > 0) tb_cat(tb, ";");
      if (formal != NULL)
         tb_istr(tb, tree_ident(formal));
      else
         tb_cat(tb, "?");
      tb_cat(tb, "=");

      if (!tree_has_value(map))
         continue;

      const size_t start = tb_len(tb);
      uint64_t span[3];
      type_t want = NULL;
      LOCAL_TEXT_BUF inner = tb_new();
      const bool joined = formal != NULL
         && tree_kind(formal) == T_PORT_DECL
         && (want = port_mapped_whole(map)) != NULL
         && format_kernel_net(tb, r, formal, want, span,
                              what == PORT_HOPS || check ? inner : NULL);

      // The name from the actual as it is written, where the kernel has
      // no joint for the port (and for the check of the two)
      LOCAL_TEXT_BUF named = tb_new();
      bool exact = true, have = false, kernel = joined;
      if (!joined || check) {
         tree_t on = NULL;
         c_abstractRegion *of = NULL;
         have = format_net_name(named, tree_value(map), r->UpperRegion, 0,
                                &exact, &on, &of);

         // That may be all of a port of the module that the instance is
         // in: the kernel knows what the port is joined to in turn
         if (!joined && have && exact && on != NULL && formal != NULL
             && tree_kind(formal) == T_PORT_DECL)
            kernel = format_port_net(tb, r, formal, of, on, want, span,
                                     what == PORT_HOPS ? inner : NULL);
      }

      if (what == PORT_SPANS) {
         tb_trim(tb, start);
         if (kernel)
            tb_printf(tb, "%"PRIx64",%"PRIu64",%"PRIu64,
                      span[0], span[1], span[2]);
         continue;
      }
      else if (what == PORT_HOPS) {
         tb_trim(tb, start);
         if (kernel)
            tb_cat(tb, tb_get(inner));
         continue;
      }

      if (!kernel && have) {
         if (!exact)
            tb_append(tb, '~');
         tb_cat(tb, tb_get(named));
      }

      if (check) {
         const char *k = joined ? tb_get(tb) + start : "";
         const char *t = have ? tb_get(named) : "";
         if (joined && have && exact && strcmp(k, t) != 0
             && !name_in_list(t, tb_get(inner))) {
            warnf("%s: port %s of %s is on %s by what the kernel joined "
                  "and on %s by its port map's actual", who,
                  istr(tree_ident(formal)), istr(tree_ident(block)), k, t);

            // And into a file, for a run whose output is not kept
            const char *file = getenv("NVC_PORT_NETS_CHECK");
            FILE *f = file[0] == '/' ? fopen(file, "a") : NULL;
            if (f != NULL) {
               fprintf(f, "%s.%s kernel=%s named=%s\n",
                       istr(tree_ident(block)), istr(tree_ident(formal)),
                       k, t);
               fclose(f);
            }
         }
         else if (getenv("NVC_PORT_NETS_CHECK")[0] == '2')
            fprintf(stderr, "#NETS %s.%s kernel=%s named=%s%s through=%s\n",
                    istr(tree_ident(block)),
                    formal != NULL ? istr(tree_ident(formal)) : "?",
                    k, have && !exact ? "~" : "", t, tb_get(inner));
      }
   }

   return (const vhpiCharT *)tb_get(tb);
}

/*
 * NVC extension: the nets that the ports of an instance are on.
 * Format: "formal1=net1;formal2=net2;...", the formals in the order and
 * the spelling of nvc_vhpi_get_port_map.
 *
 * A net is the hierarchical name of the object that the actual stands
 * for: the labels from the root instance down to the region that declares
 * it, each after a colon, then a colon and the name of the object with
 * what selects the part of it that is meant, e.g. ":TOP:G(1):FEED(3)",
 * ":TOP:V(7 downto 4)".  The region is the architecture around the
 * instance for a signal or a port of it, and the block statement or the
 * generate statement that declares the signal otherwise: each iteration of
 * a for-generate is a region of its own, so a signal declared in one is a
 * different net in every iteration.  An alias and a port of a block
 * statement are followed to what they stand for (a block's port that is
 * mapped in parts to things apart, or is open, is itself the net of what
 * is on it).  A signal of a package of a library is named by its package,
 * "@WORK:PKG:BUS(2)"; one of an instance of a package, below the region
 * that declares the instance, ":TOP:U1:PI:BUS(2)".
 *
 * Where the port is mapped whole to a name, the net is what the kernel
 * joined the port to when the design was elaborated (format_kernel_net):
 * the part is then the one that is meant whatever the actual's indices and
 * bounds are computed from, and one part has one name however it is
 * written.  A conversion on the port or on the actual is no obstacle.
 *
 * What the port is joined to may itself be a port, of the module that the
 * instance is in.  The net is then that of the signal which THAT port is
 * mapped to, and so on outwards, whatever the mode of the port: a pin
 * inside a module and a pin outside it that are joined through the
 * module's port are on one net, named by the signal furthest out
 * (":TOP:W", not ":TOP:U1:P").  A net ends at a port that is mapped in
 * parts to things apart or through a conversion of a part, or is open.
 * nvc_vhpi_get_port_map_hops gives the names of the ports that a net is
 * reached through.
 *
 * Elsewhere, and where the kernel has no such joint (a port that is only
 * read may be the very signal it is mapped to; a conversion to a record),
 * the net is named from the actual as it is written (format_net_name), with
 * the indices that can be evaluated without running the design.  If one
 * cannot, the name does not say which part is meant: it is then given
 * after a "~", the part spelled as nvc_vhpi_get_port_map spells it.  A
 * name from the actual that is all of a port of the module that the
 * instance is in is followed from that port as above, by what the kernel
 * joined the port to.  One that is a part of such a port ends there,
 * whatever the port is mapped to: it is then one of the names that
 * nvc_vhpi_get_port_map_hops gives for the pins of the same net that the
 * kernel names.
 *
 * The net is empty where it cannot be named in either way: the actual is
 * open or an expression, or the kernel's joint leads to no one part of a
 * signal with a name (a conversion to a record; bounds that cannot be
 * told) and the actual as written does not either (a signal of a package,
 * a part of an alias or of a block's port).
 *
 * Returns NULL if the handle is not an instance (a component instance or
 * the root), if the instance has no ports, or on error.  The string is
 * nvc's, and good until the next call of this, of
 * nvc_vhpi_get_port_map_spans or of nvc_vhpi_get_port_map_hops.
 *
 * With NVC_PORT_NETS_CHECK set in the environment, a net that the two ways
 * name differently is reported as a warning (and appended to the file, if
 * the variable names one by its full path; "2" prints the two names of
 * every port, and what the kernel reaches the net through).  The name from
 * the actual may be that of the net or of a port on the way to it.  The
 * two differ where one part is written in a way that is not the plainest
 * (a slice that is all of a vector), and would where either way were
 * wrong.
 */
DLLEXPORT
const vhpiCharT *nvc_vhpi_get_port_map_nets(vhpiHandleT inst_handle)
{
   return port_map_nets(inst_handle, PORT_NETS, "nvc_vhpi_get_port_map_nets");
}

/*
 * NVC extension: where in its object the net of each port of an instance
 * is, for the ports that nvc_vhpi_get_port_map_nets names by what the
 * kernel joined them to.
 * Format: "formal1=object,offset,width;formal2=...", the formals as
 * nvc_vhpi_get_port_map_nets has them: the object as a number (in hex) that
 * no other object has, and the part of it that the port is mapped to, the
 * scalar it starts at and the scalars it has (decimal).  Empty for the
 * other ports.
 *
 * Two nets whose parts overlap and are not the same part share scalars of
 * one signal, which no name of a net shows.
 *
 * Returns NULL as nvc_vhpi_get_port_map_nets does.  The string is nvc's,
 * and good until the next call of this or of the other two.
 */
DLLEXPORT
const vhpiCharT *nvc_vhpi_get_port_map_spans(vhpiHandleT inst_handle)
{
   return port_map_nets(inst_handle, PORT_SPANS, "nvc_vhpi_get_port_map_spans");
}

/*
 * NVC extension: what the net of each port of an instance is reached
 * through, for the ports that nvc_vhpi_get_port_map_nets names by what the
 * kernel joined them to.
 * Format: "formal1=name1<US>name2;formal2=...", <US> the unit separator
 * (character 31, which no name has); a last entry "!" that is no name
 * says that the net is a port of a module, beyond which is another net (the
 * port is open, mapped in parts to things apart, or through a conversion
 * that is not known to leave the wire as it is).  The formals as
 * nvc_vhpi_get_port_map_nets has them: the names, as it writes them, of the
 * ports between the port and its net, the one that the port map of the
 * instance names first.  Empty where the port map names the net itself,
 * and for the other ports.
 *
 * A pin on a port of a module is on the net of the signal that the port is
 * mapped to; another pin on the same port that nvc can only name from its
 * port map's actual has the port for its net.  The names here are what
 * shows that the two are on one net.
 *
 * Returns NULL as nvc_vhpi_get_port_map_nets does.  The string is nvc's,
 * and good until the next call of this or of the other two.
 */
DLLEXPORT
const vhpiCharT *nvc_vhpi_get_port_map_hops(vhpiHandleT inst_handle)
{
   return port_map_nets(inst_handle, PORT_HOPS, "nvc_vhpi_get_port_map_hops");
}

/*
 * NVC extension: get the type name of the 'DRIVER implicit signal for
 * a port in a component instance.
 *
 * In --std=2040 mode, 'DRIVER and 'OTHER take their type from the
 * assignment context, not the port type.  This function finds the
 * T_IMPLICIT_SIGNAL declaration of IMPLICIT_DRIVER kind for the named
 * port and returns its type name.
 *
 * Returns the type name (e.g. "LOGIC3DS", "STD_LOGIC", "INTEGER"),
 * or NULL if not found.  The returned string is statically allocated.
 */
static type_t find_driver_type(vhpiHandleT inst_handle,
                               const vhpiCharT *port_name)
{
   c_vhpiObject *obj = from_handle(inst_handle);
   if (obj == NULL) return NULL;

   c_abstractRegion *r = is_abstractRegion(obj);
   if (r == NULL || (obj->kind != vhpiCompInstStmtK
                     && obj->kind != vhpiRootInstK))
      return NULL;

   tree_t block = r->tree;
   const int ndecls = tree_decls(block);

   /* Convert port_name to an ident for comparison */
   ident_t port_id = ident_new((const char *)port_name);

   for (int i = 0; i < ndecls; i++) {
      tree_t d = tree_decl(block, i);
      if (tree_kind(d) != T_IMPLICIT_SIGNAL)
         continue;
      if (tree_subkind(d) != IMPLICIT_DRIVER)
         continue;

      /* The implicit signal's value is a T_REF to the port decl.
       * Match by comparing the port's identifier. */
      if (!tree_has_value(d))
         continue;

      tree_t val = tree_value(d);
      if (tree_kind(val) == T_REF && tree_has_ref(val)) {
         tree_t port_decl = tree_ref(val);
         if (tree_ident(port_decl) == port_id)
            return tree_type(d);
      }
   }

   return NULL;
}

DLLEXPORT
const vhpiCharT *nvc_vhpi_get_driver_type(vhpiHandleT inst_handle,
                                           const vhpiCharT *port_name)
{
   vhpi_clear_error();

   type_t t = find_driver_type(inst_handle, port_name);
   if (t == NULL)
      return NULL;

   static char type_buf[256];
   const char *tname = type_pp(t);
   snprintf(type_buf, sizeof(type_buf), "%s", tname ? tname : "?");
   return (const vhpiCharT *)type_buf;
}

/*
 * NVC extension: the user-defined attributes of a port's implicit
 * 'driver type, so a resolution-network generator can choose how a net
 * of that type is resolved from the type itself, e.g.
 *
 *    attribute resolution : string;
 *    attribute resolution of rf_air : subtype is "arena";
 *
 * Returns "NAME=value" lines (attribute names upper case, as nvc keeps
 * identifiers), the type's own attributes first, then those of the types
 * it is a subtype of; an attribute given at more than one level appears
 * once per level, nearest first.  String values are given as their
 * characters, integer and real literals as numbers; other values are left
 * out.  Only attribute specifications in the design unit that declares
 * the type are seen.  "" if the type has none; NULL if the port has no
 * implicit 'driver.  The string is statically allocated.
 */
static void append_type_attrs(text_buf_t *tb, type_t type)
{
   if (!type_has_ident(type))
      return;

   ident_t simple = ident_rfrom(type_ident(type), '.');
   tree_t unit = type_container(type);
   if (unit == NULL)
      return;

   const int ndecls = tree_decls(unit);
   for (int i = 0; i < ndecls; i++) {
      tree_t d = tree_decl(unit, i);
      if (tree_kind(d) != T_ATTR_SPEC)
         continue;
      else if (tree_class(d) != C_TYPE && tree_class(d) != C_SUBTYPE)
         continue;
      else if (tree_subkind(d) != SPEC_EXACT || !tree_has_ident2(d))
         continue;
      else if (tree_ident2(d) != simple || !tree_has_value(d))
         continue;

      tree_t value = tree_value(d);
      switch (tree_kind(value)) {
      case T_STRING:
         {
            tb_printf(tb, "%s=", istr(tree_ident(d)));
            const int nchars = tree_chars(value);
            for (int j = 0; j < nchars; j++) {
               ident_t rune = tree_ident(tree_char(value, j));
               if (ident_char(rune, 0) == '\'')
                  tb_append(tb, ident_char(rune, 1));
            }
            tb_append(tb, '\n');
         }
         break;
      case T_LITERAL:
         if (tree_subkind(value) == L_INT)
            tb_printf(tb, "%s=%"PRIi64"\n", istr(tree_ident(d)),
                      tree_ival(value));
         else if (tree_subkind(value) == L_REAL)
            tb_printf(tb, "%s=%.17g\n", istr(tree_ident(d)),
                      tree_dval(value));
         break;
      default:
         break;
      }
   }
}

DLLEXPORT
const vhpiCharT *nvc_vhpi_get_driver_type_attrs(vhpiHandleT inst_handle,
                                                 const vhpiCharT *port_name)
{
   vhpi_clear_error();

   type_t t = find_driver_type(inst_handle, port_name);
   if (t == NULL)
      return NULL;

   static text_buf_t *tb = NULL;
   if (tb == NULL)
      tb = tb_new();
   else
      tb_rewind(tb);

   for (int depth = 0; t != NULL && depth < 16; depth++) {
      append_type_attrs(tb, t);
      if (type_kind(t) == T_SUBTYPE)
         t = type_base(t);
      else
         break;
   }

   return (const vhpiCharT *)tb_get(tb);
}

// Resolve an implicit-signal decl to runtime signals.  Scalar
// implicits are ordinary signals; l3ds RECORD implicits materialize as
// a child SCOPE (named e.g. "A$other") holding per-field signals
// VALUE/STRENGTH/FLAGS/RESERVED.  Fills fld[0..2] (scalar: fld[0]
// only) and returns the field count, or 0 if not found.
static int stitch_find_implicit(rt_scope_t *scope, tree_t decl,
                                rt_signal_t **fld)
{
   fld[0] = fld[1] = fld[2] = NULL;

   rt_signal_t *sig = find_signal(scope, decl);
   if (sig == NULL) {
      ident_t id = tree_ident(decl);
      for (int i = 0; i < scope->signals.count; i++) {
         tree_t w = scope->signals.items[i]->where;
         if (w != NULL && tree_ident(w) == id) {
            sig = scope->signals.items[i];
            break;
         }
      }
   }
   if (sig != NULL) {
      fld[0] = sig;
      return 1;
   }

   // Record implicit: child scope whose name ends with the decl ident
   const char *want = istr(tree_ident(decl));
   for (int i = 0; i < scope->children.count; i++) {
      rt_scope_t *cs = scope->children.items[i];
      const char *cn = istr(cs->name);
      const size_t cl = strlen(cn), wl = strlen(want);
      if (cl < wl || strcasecmp(cn + cl - wl, want) != 0)
         continue;
      for (int j = 0; j < cs->signals.count; j++) {
         tree_t w = cs->signals.items[j]->where;
         if (w == NULL)
            continue;
         const char *fn = istr(tree_ident(w));
         if (strcasecmp(fn, "VALUE") == 0)
            fld[0] = cs->signals.items[j];
         else if (strcasecmp(fn, "STRENGTH") == 0)
            fld[1] = cs->signals.items[j];
         else if (strcasecmp(fn, "FLAGS") == 0)
            fld[2] = cs->signals.items[j];
      }
      if (fld[0] != NULL && fld[1] != NULL && fld[2] != NULL)
         return 3;
   }

   fld[0] = fld[1] = fld[2] = NULL;
   return 0;
}

/*
 * The member of a net of switches, the signal that the net is, by the name
 * of the net: the signal, the scalar of it that the net is (-1: a signal
 * of one scalar, as it is), and its type.
 */
static bool stitch_member_named(const char *net_path, rt_signal_t **member,
                                int32_t *elem, type_t *type)
{
   // Trailing "(N)" groups index one element of a vector net signal
   // (per-bit strength nets key by the indexed port-map actual), or of
   // a word of a memory of nets, "(W)(B)" (ivtest pr1703346: the
   // memory's element nets were declined, so their strength drivers
   // went through the VHDL resolution and read x).  Strip them for name
   // resolution; the element offset passes to registration.
   const char *np = net_path;
   const size_t nl = strlen(np);
   LOCAL char *nbase = xmalloc(nl + 1);
   int64_t vidx[8];
   int nidx = 0;
   {
      size_t bl = nl;
      while (bl >= 4 && np[bl - 1] == ')' && nidx < 8) {
         size_t lp = bl - 1;
         while (lp > 0 && np[lp] != '(')
            lp--;
         if (lp == 0 || np[lp] != '(')
            break;
         char *end = NULL;
         const long v = strtol(np + lp + 1, &end, 10);
         if (end == NULL || end != np + bl - 1 || v < 0)
            break;
         vidx[nidx++] = v;            // innermost first
         bl = lp;
      }
      memcpy(nbase, np, bl);
      nbase[bl] = '\0';
   }

   vhpiHandleT nh = vhpi_handle_by_name(nidx > 0 ? nbase : np, NULL);
   if (nh == NULL) { if (getenv("NVC_STITCH_DEBUG")) fprintf(stderr, "#STITCH ext decline @%d\\n", 8); return false; }
   c_vhpiObject *obj = from_handle(nh);
   if (obj == NULL) { if (getenv("NVC_STITCH_DEBUG")) fprintf(stderr, "#STITCH ext decline @%d\\n", 9); return false; }
   c_objDecl *decl = is_objDecl(obj);
   if (decl == NULL) { if (getenv("NVC_STITCH_DEBUG")) fprintf(stderr, "#STITCH ext decline @%d\\n", 10); return false; }
   rt_signal_t *sig = vhpi_get_signal_objDecl(decl);
   if (sig == NULL) { if (getenv("NVC_STITCH_DEBUG")) fprintf(stderr, "#STITCH ext decline @%d\\n", 11); return false; }

   if (nidx > 0) {
      // The element's offset in the signal's storage (left to right,
      // the outer index first): per index, its position in that
      // dimension's range (high - v for downto, v - low for to) times
      // the width of an element of that dimension.  The indices must
      // reach a scalar element.
      type_t t = tree_type(decl->decl.tree);
      int64_t off = 0;
      for (int k = nidx - 1; k >= 0; k--) {
         // An unconstrained port has no range in its type (its member is
         // found by what an end is joined to)
         if (t == NULL || !type_is_array(t) || dimension_of(t) != 1
             || type_is_unconstrained(t))
            { if (getenv("NVC_STITCH_DEBUG")) fprintf(stderr, "#STITCH ext decline @%d\\n", 14); return false; }
         tree_t r = range_of(t, 0);
         int64_t low, high;
         if (tree_subkind(r) == RANGE_EXPR || !folded_bounds(r, &low, &high))
            { if (getenv("NVC_STITCH_DEBUG")) fprintf(stderr, "#STITCH ext decline @%d\\n", 15); return false; }
         if (vidx[k] < low || vidx[k] > high)
            { if (getenv("NVC_STITCH_DEBUG")) fprintf(stderr, "#STITCH ext decline @%d\\n", 13); return false; }
         const int64_t pos = tree_subkind(r) == RANGE_DOWNTO
            ? high - vidx[k] : vidx[k] - low;
         t = type_elem(t);
         off += pos * (int64_t)type_width(t);
      }
      if (type_width(t) != 1 || off >= (int64_t)signal_width(sig))
         { if (getenv("NVC_STITCH_DEBUG")) fprintf(stderr, "#STITCH ext decline @%d\\n", 16); return false; }
      *elem = (int32_t)off;
   }

   *member = sig;
   *type = tree_type(decl->decl.tree);
   return true;
}

// The port of an instance by its name, if its port map maps it whole to a
// name: only then does what the kernel joined it to say where it goes
static tree_t stitch_end_port(c_abstractRegion *r, ident_t port_id)
{
   tree_t block = r->tree;

   const int nparams = tree_params(block);
   for (int i = 0; i < nparams; i++) {
      tree_t map = tree_param(block, i);
      tree_t formal = port_map_formal(block, map);
      if (formal != NULL && tree_ident(formal) == port_id
          && tree_kind(formal) == T_PORT_DECL
          && port_mapped_whole(map) != NULL)
         return formal;
   }

   return NULL;
}

// How the solver is to read and write a scalar of a signal: the kind of
// the scalars of the signal's type, whatever a type of arrays of them is
// called (0 std_logic, 1 logic3d, 2 logic3ds); -1 for a type that the
// solver has no values of
static int stitch_type_code(type_t type)
{
   while (type != NULL && type_is_array(type))
      type = type_elem(type);

   if (type == NULL)
      return -1;

   // By what the type is called, or anything that it is a subtype of: a
   // wire of a subtype of the designer's (subtype wire_t is
   // resolved_logic3d) is of the kind of what that is made from.  (logic3d
   // is itself a subtype, of natural: its name is on the way to the base)
   for (type_t t = type; ; t = type_base(t)) {
      const char *tname = type_pp(t);
      if (tname == NULL)
         ;
      else if (strstr(tname, "logic3ds") || strstr(tname, "LOGIC3DS"))
         return 2;
      else if (strstr(tname, "logic3d") || strstr(tname, "LOGIC3D"))
         return 1;

      if (type_kind(t) != T_SUBTYPE)
         break;
   }

   const well_known_t wk = is_well_known(type_ident(type_base_recur(type)));
   return (wk == W_IEEE_ULOGIC || wk == W_IEEE_LOGIC) ? 0 : -1;
}

// A member of a net of switches: a signal, and the scalar of it that the
// net is (-1: a signal of one scalar, as it is)
typedef struct {
   rt_signal_t *signal;
   int32_t      elem;
   type_t       type;
} stitch_member_t;

/*
 * NVC extension (#75): register a tran net's static endpoint sets with
 * the kernel net solver.  Per tran endpoint i: insts[i]/ports[i] name a
 * component-instance port whose IMPLICIT_DRIVER / IMPLICIT_OTHER
 * signals are the contributor and the exclude-self view.  net_sig, if
 * not NULL, is the net's parent signal, added as a member endpoint
 * (contributor + rest-of-net view target).  Returns 1 when the kernel
 * accepted the net, 0 to keep the caller's fallback behaviour.
 *
 * The net may be reached from an end through ports that have a value of
 * their own (follow_hops: a port of mode out or buffer of a module that the
 * end is in, one that is mapped through a conversion or to a signal of
 * scalars of another size, and every port after such a one on the way
 * out).  Each of those is a member of the net as well: the solver counts
 * what drives it and gives it the value of the rest of the net, so that
 * the port shows inside its module what is on the wire outside.
 *
 * `id` is a number of the caller's for this net (-1: none), and `others`,
 * if not NULL, has for each end that is an end of a switch the number of
 * the net that the switch's other end is on (-1: no end of a switch).  The
 * ends of a net that are switches to one and the same other net are a
 * group: what such an end hears of this net leaves out what all the ends
 * of its group say -- that came from the other net, and would go round
 * between the two.  The kernel makes the groups, and makes them anew when
 * shorts join nets or part them (nvc_vhpi_stitch_short).
 *
 * A net with no end at all (nep 0) is a wire that only shorts have
 * something on: its signal, by net_path.
 *
 * An end whose number in `others` is NVC_STITCH_FOLLOW (-2) is no end of
 * the net: it is a short's own pin, which says and hears nothing.  Its port
 * is followed as any pin's is -- the ports on its way to the wire's signal
 * that have a value of their own are members of the wire, and if net_path
 * does not name a signal, the wire's signal is what the pin is joined to.
 */
#define NVC_STITCH_FOLLOW (-2)

DLLEXPORT
int nvc_vhpi_stitch_net2(int nep, const vhpiCharT **inst_paths,
                         const vhpiCharT **ports, const int32_t *others,
                         const vhpiCharT *net_path, int32_t id)
{
   vhpi_clear_error();

   const bool dbg = getenv("NVC_STITCH_DEBUG") != NULL;
#define STITCH_DECLINE(n) do {                                          \
      if (dbg) fprintf(stderr, "#STITCH ext decline @%d\n", n);         \
      return 0;                                                         \
   } while (0)

   if (nep < 0 || (nep == 0 && net_path == NULL))
      STITCH_DECLINE(1);

   // The ends, then the members
   LOCAL sig_shared_t **drv_ss = xcalloc_array((nep + 1) * 3, sizeof(*drv_ss));
   LOCAL sig_shared_t **oth_ss = xcalloc_array((nep + 1) * 3, sizeof(*oth_ss));
   LOCAL sig_shared_t **echo_ss = xcalloc_array(nep + 1, sizeof(*echo_ss));
   LOCAL uint8_t *dtypes = xcalloc_array(nep + 1, 1);
   LOCAL uint8_t *otypes = xcalloc_array(nep + 1, 1);
   LOCAL int32_t *elems = xcalloc_array(nep + 1, sizeof(int32_t));
   LOCAL int32_t *oths = xcalloc_array(nep + 1, sizeof(int32_t));
   LOCAL c_abstractRegion **end_regions =
      xcalloc_array(nep, sizeof(*end_regions));
   LOCAL tree_t *end_decls = xcalloc_array(nep, sizeof(tree_t));
   int n = 0;

   for (int i = 0; i < nep; i++) {
      vhpiHandleT ih = vhpi_handle_by_name((const char *)inst_paths[i], NULL);
      if (ih == NULL) STITCH_DECLINE(2);
      c_vhpiObject *obj = from_handle(ih);
      if (obj == NULL) STITCH_DECLINE(3);
      c_abstractRegion *r = is_abstractRegion(obj);
      if (r == NULL) STITCH_DECLINE(4);

      rt_scope_t *scope = vhpi_get_scope_abstractRegion(r);
      if (scope == NULL) STITCH_DECLINE(5);

      char port_upper[256];
      {
         const char *pn = (const char *)ports[i];
         size_t k = 0;
         for (; pn[k] != '\0' && k < sizeof(port_upper) - 1; k++)
            port_upper[k] = toupper((unsigned char)pn[k]);
         port_upper[k] = '\0';
      }
      ident_t port_id = ident_new(port_upper);
      tree_t block = r->tree;
      const int ndecls = tree_decls(block);

      end_regions[i] = r;
      end_decls[i] = stitch_end_port(r, port_id);

      // (a short's own pin: followed below, and no end)
      if (others != NULL && others[i] == NVC_STITCH_FOLLOW)
         continue;

      rt_signal_t *drv_f[3] = { NULL, NULL, NULL };
      rt_signal_t *oth_f[3] = { NULL, NULL, NULL };
      int drv_nf = 0, oth_nf = 0;
      const char *tname = NULL;
      int tkind = -1;

      for (int j = 0; j < ndecls; j++) {
         tree_t d = tree_decl(block, j);
         if (tree_kind(d) != T_IMPLICIT_SIGNAL)
            continue;
         const int sk = tree_subkind(d);
         if (sk != IMPLICIT_DRIVER && sk != IMPLICIT_OTHER)
            continue;
         if (!tree_has_value(d))
            continue;
         tree_t val = tree_value(d);
         if (tree_kind(val) != T_REF || !tree_has_ref(val))
            continue;
         if (tree_ident(tree_ref(val)) != port_id)
            continue;

         rt_signal_t *fld[3];
         const int nf = stitch_find_implicit(scope, d, fld);
         if (nf == 0) {
            if (dbg)
               fprintf(stderr, "#STITCH no runtime signal for %s\n",
                       istr(tree_ident(d)));
            return 0;
         }
         if (sk == IMPLICIT_DRIVER) {
            memcpy(drv_f, fld, sizeof(drv_f));
            drv_nf = nf;
            tname = type_pp(tree_type(d));
            tkind = stitch_type_code(tree_type(d));
         }
         else {
            memcpy(oth_f, fld, sizeof(oth_f));
            oth_nf = nf;
         }
      }

      // A pure-driver endpoint (strength buffer: writes y'driver, never
      // reads y'other) has no IMPLICIT_OTHER — the solver simply skips
      // its view writes.  Only the 'driver side is mandatory.
      if (drv_nf == 0 || tname == NULL)
         STITCH_DECLINE(7);

      // The kind of the pin is that of its 'driver (stitch_type_code: by
      // the name of its type or of what that is a subtype of); one of no
      // kind is taken for std_logic, as it always was
      const uint8_t t = tkind < 0 ? 0 : (uint8_t)tkind;
      if (t == 2 && (drv_nf != 3 || (oth_nf != 0 && oth_nf != 3)))
         STITCH_DECLINE(12);

      for (int f = 0; f < 3; f++) {
         drv_ss[n*3 + f] = drv_f[f] ? &(drv_f[f]->shared) : NULL;
         oth_ss[n*3 + f] = oth_f[f] ? &(oth_f[f]->shared) : NULL;
      }
      dtypes[n] = otypes[n] = t;
      elems[n] = -1;
      oths[n] = others != NULL ? others[i] : -1;

      // The port signal itself: its edge into the member duplicates
      // this endpoint's 'driver (STD_MX auto-connect), so the solver
      // must exclude it from the member fold.  Best-effort — a missing
      // handle just skips the exclusion for this endpoint.
      echo_ss[n] = NULL;
      {
         LOCAL_TEXT_BUF pb = tb_new();
         tb_printf(pb, "%s.%s", (const char *)inst_paths[i],
                   (const char *)ports[i]);
         vhpiHandleT ph = vhpi_handle_by_name(tb_get(pb), NULL);
         if (ph != NULL) {
            c_vhpiObject *pobj = from_handle(ph);
            c_objDecl *pdecl = pobj ? is_objDecl(pobj) : NULL;
            rt_signal_t *psig = pdecl ? vhpi_get_signal_objDecl(pdecl) : NULL;
            if (psig != NULL)
               echo_ss[n] = &(psig->shared);
         }
      }
      n++;
   }

   if (net_path == NULL)
      return x_stitch_net_register(n, drv_ss, oth_ss, dtypes, otypes,
                                   echo_ss, NULL, elems, oths, id) ? 1 : 0;

   // The members.  Each end says, by what the kernel joined its port to,
   // which signal the net is, and which ports on the way to it have a
   // value of their own
   LOCAL stitch_member_t *mem = NULL;
   int nmem = 0;
   bool joined_root = false;

   stitch_member_t root = { .elem = -1 };
   const bool named = stitch_member_named((const char *)net_path,
                                          &(root.signal), &(root.elem),
                                          &(root.type));

   for (int i = 0; i < nep; i++) {
      net_hop_t hops[NET_MAX_HOPS];
      const int nhops = end_decls[i] == NULL ? 0
         : port_joined_hops(end_regions[i], end_decls[i], false, hops,
                            NET_MAX_HOPS);

      for (int k = 0; k < nhops; k++) {
         const net_part_t *part = &(hops[k].part);
         const bool last = (k == nhops - 1);
         if (!last && !hops[k].own)
            continue;
         else if (part->width != 1) {
            if (last)
               break;       // Not on one scalar: as an end without a joint
            STITCH_DECLINE(19);
         }

         const stitch_member_t m = {
            .signal = part->signal,
            .elem   = signal_width(part->signal) == 1
                         ? -1 : (int32_t)part->offset,
            .type   = tree_type(part->signal->where),
         };

         if (last) {
            // What the ports of the net's ends are joined to: of every
            // end that is joined to a signal, to the same scalar of the
            // same one.  Ends that are not are on different wires,
            // whatever put them on one net
            if (!named && !joined_root) {
               root = m;
               joined_root = true;
            }
            else if (!named && (m.signal != root.signal
                                || m.elem != root.elem))
               STITCH_DECLINE(18);
         }
         else {
            int at = 0;
            while (at < nmem && (mem[at].signal != m.signal
                                 || mem[at].elem != m.elem))
               at++;

            if (at == nmem) {
               mem = xrealloc_array(mem, nmem + 1, sizeof(*mem));
               mem[nmem++] = m;
            }
         }
      }
   }

   if (!named && !joined_root)
      STITCH_DECLINE(17);

   const int total = n + 1 + nmem;
   drv_ss = xrealloc_array(drv_ss, total * 3, sizeof(*drv_ss));
   oth_ss = xrealloc_array(oth_ss, total * 3, sizeof(*oth_ss));
   echo_ss = xrealloc_array(echo_ss, total, sizeof(*echo_ss));
   dtypes = xrealloc_array(dtypes, total, 1);
   otypes = xrealloc_array(otypes, total, 1);
   elems = xrealloc_array(elems, total, sizeof(int32_t));
   oths = xrealloc_array(oths, total, sizeof(int32_t));

   for (int k = -1; k < nmem; k++) {
      const stitch_member_t *m = k < 0 ? &root : &(mem[k]);
      if (k >= 0 && m->signal == root.signal && m->elem == root.elem)
         continue;   // The net's signal itself

      // The kind of the member is that of its scalars.  The net's signal
      // is taken for std_logic if it is of no kind (as it always was); a
      // port on the way that the solver has no values of cannot be one
      // wire with the rest
      int kind = stitch_type_code(m->type);
      if (kind < 0) {
         if (k >= 0)
            STITCH_DECLINE(20);
         kind = 0;
      }

      drv_ss[n*3] = &(m->signal->shared);
      oth_ss[n*3] = &(m->signal->shared);   // member: view deposits back
      drv_ss[n*3+1] = drv_ss[n*3+2] = NULL;
      oth_ss[n*3+1] = oth_ss[n*3+2] = NULL;
      dtypes[n] = otypes[n] = kind;
      echo_ss[n] = NULL;
      elems[n] = m->elem;
      oths[n] = -1;
      n++;
   }

#undef STITCH_DECLINE

   return x_stitch_net_register(n, drv_ss, oth_ss, dtypes, otypes, echo_ss,
                                (const char *)net_path, elems, oths,
                                id) ? 1 : 0;
}

// The net of a port of an instance, by the port's name ("<instance>.<port>",
// with "(N)" for one scalar of a vector): the name of what the kernel joined
// the port to, furthest out, as the resolver plugin has the net.  NULL if
// the name is that of no port of an instance that is mapped whole to a name,
// or the port is where its net ends (it is open, or mapped through a
// function that is the designer's).  The caller frees the name.
static char *stitch_port_net(const char *path, int32_t elem)
{
   size_t end = strlen(path);
   while (end > 0 && path[end - 1] == ')') {
      size_t lp = end - 1;
      while (lp > 0 && path[lp] != '(')
         lp--;
      if (path[lp] != '(')
         break;
      end = lp;
   }

   size_t dot = end;
   while (dot > 0 && path[dot - 1] != '.' && path[dot - 1] != ':')
      dot--;
   if (dot < 2 || end - dot == 0 || end - dot >= 256)
      return NULL;

   LOCAL char *inst = xmalloc(dot);
   memcpy(inst, path, dot - 1);
   inst[dot - 1] = '\0';

   vhpiHandleT ih = vhpi_handle_by_name(inst, NULL);
   vhpi_clear_error();
   c_vhpiObject *obj = ih != NULL ? from_handle(ih) : NULL;
   c_abstractRegion *r = obj != NULL ? is_abstractRegion(obj) : NULL;
   if (r == NULL)
      return NULL;

   char up[256];
   for (size_t k = dot; k < end; k++)
      up[k - dot] = toupper((unsigned char)path[k]);
   up[end - dot] = '\0';

   const ident_t port_id = ident_new(up);
   tree_t port = stitch_end_port(r, port_id);
   net_hop_t hops[NET_MAX_HOPS];
   int nhops = 0;
   type_t want = NULL;

   if (port != NULL) {
      nhops = port_object_hops(r, port, false, hops, NET_MAX_HOPS);
      if (nhops < 2)
         return NULL;

      // One scalar of a port of several: the same scalar of each hop, if
      // each is all of the port
      want = tree_type(port);
      if (elem >= 0) {
         const int64_t width = hops[0].part.width;
         if (elem >= width || !type_is_array(want))
            return NULL;

         for (int k = 0; k < nhops; k++) {
            if (hops[k].part.width != width)
               return NULL;
            hops[k].part.offset += elem;
            hops[k].part.width = 1;
         }
         want = type_elem(want);
      }
      else if (hops[nhops - 1].part.width != 1)
         return NULL;
   }
   else {
      // A port that is not mapped whole to a name: one scalar of it, by
      // what its own part of the port map joins it to (pv(1) => b)
      if (r->tree == NULL || tree_kind(r->tree) != T_BLOCK)
         return NULL;

      const int nports = tree_ports(r->tree);
      for (int i = 0; port == NULL && i < nports; i++) {
         if (tree_ident(tree_port(r->tree, i)) == port_id)
            port = tree_port(r->tree, i);
      }
      if (port == NULL)
         return NULL;

      net_part_t part = {};
      bool one_signal;
      int64_t width = 0;
      part.signal = port_object(r, port, &width, &one_signal);
      if (part.signal == NULL || !one_signal)
         return NULL;

      want = tree_type(port);
      int64_t scalar = 0;
      if (elem >= 0) {
         if (elem >= width || !type_is_array(want))
            return NULL;
         scalar = elem;
         want = type_elem(want);
      }
      else if (width != 1)
         return NULL;

      // The nexus that has the scalar.  A part of the port map may be of
      // several scalars that the kernel has as one (a slice that is mapped
      // to a vector with one driver): that part is followed, and the
      // scalar is as far into each hop as it is into the part
      rt_nexus_t *n = &(part.signal->nexus);
      unsigned at = 0;
      for (; at < part.signal->n_nexus && n != NULL; at++, n = n->chain) {
         const int64_t first = n->offset / n->size;
         if (scalar >= first && scalar < first + n->width)
            break;
      }
      if (n == NULL || at == part.signal->n_nexus)
         return NULL;

      part.offset = n->offset / n->size;
      part.width = n->width;
      const int64_t inner = scalar - part.offset;

      nhops = follow_hops(part, false, hops, NET_MAX_HOPS);
      if (nhops < 2)
         return NULL;

      for (int k = 0; k < nhops; k++) {
         if (hops[k].part.width != part.width)
            return NULL;
         hops[k].part.offset += inner;
         hops[k].part.width = 1;
      }
   }

   LOCAL_TEXT_BUF tb = tb_new();
   if (!format_hops(tb, r, hops, nhops, want, NULL, NULL))
      return NULL;

   return xstrdup(tb_get(tb));
}

// An end of a short, by its name: the wire that the solver has by that
// name; else the name is to be that of a signal -- of one that is a member
// of a wire (a port on the way to the wire's signal), that wire; of a port
// of an instance, the net of what the port is mapped to; of a signal that
// is on no net yet and can be made a wire of its own (fresh: one scalar of
// std_ulogic or of logic3d), that signal.  False if the name is none of
// these.
typedef struct {
   const char  *name;     // The wire's name, as the solver has or gets it
   char        *own;      // ... if it was made here (the caller frees it)
   rt_signal_t *signal;   // The signal, if it was looked up
   int32_t      elem;
   bool         fresh;
} stitch_short_end_t;

static bool stitch_short_end(const char *path, stitch_short_end_t *e,
                             int depth)
{
   e->name   = path;
   e->own    = NULL;
   e->signal = NULL;
   e->elem   = -1;
   e->fresh  = false;

   if (path == NULL || *path == '\0')
      return false;
   else if (x_stitch_is_wire(path))
      return true;

   type_t type = NULL;
   if (!stitch_member_named(path, &(e->signal), &(e->elem), &type)) {
      vhpi_clear_error();
      return false;
   }

   // (a name that is found by its signal is a name of the wire from here
   // on: the next call finds it at once, and so does %v)
   const char *wire = x_stitch_wire_of(&(e->signal->shared), e->elem);
   if (wire != NULL) {
      (void)x_stitch_net_alias(wire, path);
      e->name = wire;
      return true;
   }

   // A port of an instance is a name of the net of what it is mapped to
   char *net = depth < 2 ? stitch_port_net(path, e->elem) : NULL;
   if (net != NULL) {
      stitch_short_end_t outer;
      if (!stitch_short_end(net, &outer, depth + 1)) {
         free(net);
         return false;
      }

      e->signal = outer.signal;
      e->elem   = outer.elem;
      e->fresh  = outer.fresh;
      if (outer.own != NULL) {
         e->own = outer.own;
         free(net);
      }
      else if (outer.name == net)
         e->own = net;
      else
         free(net);
      e->name = e->own != NULL ? e->own : outer.name;

      if (!e->fresh)
         (void)x_stitch_net_alias(e->name, path);
      return true;
   }

   // A signal of another type would be read and written as what it is not,
   // one of several scalars as one of them, and scalars of another size
   // than the kind's (a type of the designer's that is named like one of
   // the library's) are no scalars of that kind
   const int kind = stitch_type_code(type);
   const unsigned size = e->signal->nexus.size;
   if ((kind != 0 && kind != 1)
       || (kind == 0 && size != 1)
       || (kind == 1 && size != 1 && size != 2 && size != 4)
       || (e->elem < 0 && signal_width(e->signal) != 1))
      return false;

   e->fresh = true;
   return true;
}

// A short is put in or taken out, each end as stitch_short_end has it
static int stitch_short_apply(const char *path_a, const char *path_b, bool on)
{
   // Both ends are looked at before a wire is made of either: a short that
   // cannot be put in leaves nothing behind
   stitch_short_end_t a, b;
   int result = 0;
   if (!stitch_short_end(path_a, &a, 0))
      return 0;
   else if (!stitch_short_end(path_b, &b, 0))
      ;
   else if (!on)
      result = !a.fresh && !b.fresh && x_stitch_short(a.name, b.name, false);
   else if (a.fresh && b.fresh && a.signal == b.signal && a.elem == b.elem)
      result = 1;   // A signal with itself: nothing to join
   else if (a.fresh && !nvc_vhpi_stitch_net2(0, NULL, NULL, NULL,
                                             (const vhpiCharT *)a.name, -1))
      ;
   else if (b.fresh && !nvc_vhpi_stitch_net2(0, NULL, NULL, NULL,
                                             (const vhpiCharT *)b.name, -1))
      ;
   else {
      // (a wire that was made of what a port is mapped to is named by the
      // port as well)
      if (a.fresh && a.name != path_a)
         (void)x_stitch_net_alias(a.name, path_a);
      if (b.fresh && b.name != path_b)
         (void)x_stitch_net_alias(b.name, path_b);

      result = x_stitch_short(a.name, b.name, true) ? 1 : 0;
   }

   free(a.own);
   free(b.own);
   return result;
}

// What was asked for where no wire can be made (x_stitch_can_register):
// before the first cycle -- another plugin may yet register the net of the
// same signal -- or inside an update phase.  Done, in the order of the
// calls, before the next update phase (x_stitch_defer)
typedef struct {
   char *a, *b;
   bool  on;
} stitch_request_t;

static stitch_request_t *stitch_requests = NULL;
static int stitch_nrequests = 0, stitch_requests_max = 0;

static void stitch_requests_run(void)
{
   // (taken off first: what is done here may be asked to wait again)
   stitch_request_t *reqs = stitch_requests;
   const int n = stitch_nrequests;
   stitch_requests = NULL;
   stitch_nrequests = stitch_requests_max = 0;

   for (int i = 0; i < n; i++) {
      (void)stitch_short_apply(reqs[i].a, reqs[i].b, reqs[i].on);
      free(reqs[i].a);
      free(reqs[i].b);
   }

   free(reqs);
}

/*
 * NVC extension (#75): a switch of the library sv2vhdl (sv_tran.vhd) whose
 * two ends are pins of nets that the kernel's net solver has
 * (nvc_vhpi_stitch_net2).  The solver passes values through it itself from
 * here on, with no delay: what is on one side of the switch is on the
 * other in the same cycle, through any number of switches.  The process
 * of the switch is given nothing and asked nothing.
 *
 * inst_path names the instance; kind says what the switch does: 1 sv_tran,
 * 2 sv_rtran, 3 sv_tranif0, 4 sv_tranif1, 5 sv_rtranif0, 6 sv_rtranif1 (in
 * the kind of logic that its architecture has it in: the 'driver of its
 * ends says which).  The two ends are the two ports of the instance that
 * have a 'driver; the control of a gated switch is its port CTRL.
 *
 * Returns 1 if the solver has the switch; 0 if not (it is no switch as
 * the library has them, its ends are not the two ends of one switch as the
 * solver's nets have them, or this is not --std=2040): the switch is its
 * process's then, a delta cycle from one side to the other.
 */
DLLEXPORT
int nvc_vhpi_stitch_switch(const vhpiCharT *inst_path, int32_t kind)
{
   vhpi_clear_error();

   if (inst_path == NULL || standard() != STD_MX)
      return 0;

   vhpiHandleT ih = vhpi_handle_by_name((const char *)inst_path, NULL);
   c_vhpiObject *obj = ih != NULL ? from_handle(ih) : NULL;
   c_abstractRegion *r = obj != NULL ? is_abstractRegion(obj) : NULL;
   rt_scope_t *scope = r != NULL ? vhpi_get_scope_abstractRegion(r) : NULL;
   if (scope == NULL)
      return 0;

   // The 'driver of each port that the architecture has one of: two
   tree_t block = r->tree;
   const int ndecls = tree_decls(block);
   rt_signal_t *drv[2] = { NULL, NULL };
   int n = 0;

   for (int j = 0; j < ndecls; j++) {
      tree_t d = tree_decl(block, j);
      if (tree_kind(d) != T_IMPLICIT_SIGNAL
          || tree_subkind(d) != IMPLICIT_DRIVER || !tree_has_value(d))
         continue;

      tree_t val = tree_value(d);
      if (tree_kind(val) != T_REF || !tree_has_ref(val))
         continue;

      rt_signal_t *fld[3];
      if (n == 2 || stitch_find_implicit(scope, d, fld) == 0)
         return 0;

      drv[n++] = fld[0];
   }

   if (n != 2)
      return 0;

   // The control of a gated switch: the signal of its port, which is the
   // signal that the port is mapped to where nvc made the port a name of
   // that (the kernel finds the scalar of it: stitch_ctl_nexus)
   sig_shared_t *ctl = NULL;
   if (kind >= 3) {
      LOCAL_TEXT_BUF pb = tb_new();
      tb_printf(pb, "%s.ctrl", (const char *)inst_path);
      vhpiHandleT ph = vhpi_handle_by_name(tb_get(pb), NULL);
      c_vhpiObject *pobj = ph != NULL ? from_handle(ph) : NULL;
      c_objDecl *pdecl = pobj != NULL ? is_objDecl(pobj) : NULL;
      rt_signal_t *psig = pdecl != NULL ? vhpi_get_signal_objDecl(pdecl) : NULL;
      vhpi_clear_error();
      if (psig == NULL)
         return 0;

      ctl = &(psig->shared);
   }

   return x_stitch_switch(&(drv[0]->shared), &(drv[1]->shared), kind, ctl,
                          scope) ? 1 : 0;
}

/*
 * NVC extension: a short between two wires is put in (on not 0) or taken
 * out.  The two are one net while there is a short between them: what
 * drives one is on the other in the same cycle, and a pin on one of them
 * hears what everything on either says.  This is what sv_alias is in a
 * design.  It may be called while the simulation runs
 * (sv_net_pkg.sv_net_short does, from VHDL): the short is there, or gone,
 * in the next cycle.
 *
 * A wire is named by its signal, by a port that it is reached through, or
 * by any port of an instance that is mapped to it (".top.w", "top.u1.p",
 * ":top:w(3)").  A wire is a net that nvc_vhpi_stitch_net2 registered; a
 * signal that is on none (one that has no pin on it) becomes one here when
 * a short is put on it, if it is one scalar of std_ulogic or of logic3d.
 * Before the first cycle (a plugin's callback at the start of simulation)
 * that waits until every plugin has registered its nets.
 *
 * Shorts between the same two wires are counted: the two are one net until
 * as many are taken out as were put in.  Returns 1 if both are wires and,
 * for a short that is taken out, there was one between them; else 0.  (Of
 * a request that has to wait the answer is 1 if both can be wires: whether
 * there is a short to take out is known when it is done.)  Shorts are of
 * --std=2040: in another standard the answer is 0.
 */
DLLEXPORT
int nvc_vhpi_stitch_short(const vhpiCharT *path_a, const vhpiCharT *path_b,
                          int on)
{
   vhpi_clear_error();

   if (path_a == NULL || path_b == NULL)
      return 0;

   // The names of signals are looked up through VHPI, which nvc has while
   // a design runs with a plugin loaded (--load).  Every design with a
   // switch or an sv_alias in it runs with the resolver plugin; one of
   // plain signals only, shorted from VHDL, has to as well
   if (global_context == NULL || global_context->model == NULL) {
      static bool said = false;
      if (!said && on) {
         said = true;
         warnf("a short between %s and %s is not put in: the names of nets "
               "are looked up through VHPI, which nvc has while a design "
               "runs with a plugin loaded (--load, the resolver plugin of "
               "the sv2vhdl library)",
               (const char *)path_a, (const char *)path_b);
      }
      return 0;
   }
   else if (standard() != STD_MX) {
      // (the solver gives a wire its value through a source that only
      // mixed mode knows for what it is)
      static bool said = false;
      if (!said && on) {
         said = true;
         warnf("a short between %s and %s is not put in: shorts are of "
               "--std=2040", (const char *)path_a, (const char *)path_b);
      }
      return 0;
   }

   const char *a = (const char *)path_a, *b = (const char *)path_b;

   // A wire may have to be made, and cannot be here; or something is
   // waiting already, which this has to come after
   if (stitch_nrequests > 0 || !x_stitch_can_register()) {
      stitch_short_end_t ea, eb;
      const bool known = stitch_short_end(a, &ea, 0);
      const bool both = known && stitch_short_end(b, &eb, 0);
      // (a short that is taken out of a signal that is no wire is none,
      // unless something that waits makes a wire of it first)
      const bool wait = both
         && (stitch_nrequests > 0 || (on && (ea.fresh || eb.fresh)));
      free(known ? ea.own : NULL);
      free(both ? eb.own : NULL);

      if (!both)
         return 0;
      else if (wait) {
         if (stitch_nrequests == stitch_requests_max) {
            stitch_requests_max = MAX(8, stitch_requests_max * 2);
            stitch_requests = xrealloc_array(stitch_requests,
                                             stitch_requests_max,
                                             sizeof(stitch_request_t));
         }

         stitch_requests[stitch_nrequests++] =
            (stitch_request_t){ xstrdup(a), xstrdup(b), on != 0 };
         x_stitch_defer(stitch_requests_run);
         return 1;
      }
   }

   return stitch_short_apply(a, b, on != 0);
}

// VHPIDIRECT sv_net_pkg.sv_net_short (the string ABI is pointer, length):
// nvc_vhpi_stitch_short from VHDL
int32_t sv2vhdl_net_short(const uint8_t *a, int64_t alen, const uint8_t *b,
                          int64_t blen, int32_t plug)
{
   if (a == NULL || b == NULL || alen <= 0 || blen <= 0
       || alen > 65536 || blen > 65536)
      return 0;

   LOCAL char *pa = xmalloc((size_t)alen + 1);
   LOCAL char *pb = xmalloc((size_t)blen + 1);
   memcpy(pa, a, alen);
   pa[alen] = 0;
   memcpy(pb, b, blen);
   pb[blen] = 0;

   return nvc_vhpi_stitch_short((const vhpiCharT *)pa,
                                (const vhpiCharT *)pb, plug != 0);
}

// The same without the switches' other ends
DLLEXPORT
int nvc_vhpi_stitch_net(int nep, const vhpiCharT **inst_paths,
                        const vhpiCharT **ports, const vhpiCharT *net_path)
{
   return nvc_vhpi_stitch_net2(nep, inst_paths, ports, NULL, net_path, -1);
}

/*
 * NVC extension: another name of a net that nvc_vhpi_stitch_net registered
 * under net_path: the path of a port of a module that the net is reached
 * through, as nvc_vhpi_get_port_map_hops names it (":TOP:U1:P" or
 * ".top.u1.p").  A strength query (%v) from inside the module asks for the
 * net by that port.  Returns 1 if the kernel has the net, else 0.
 */
DLLEXPORT
int nvc_vhpi_stitch_net_alias(const vhpiCharT *net_path,
                              const vhpiCharT *alias)
{
   vhpi_clear_error();

   return x_stitch_net_alias((const char *)net_path,
                             (const char *)alias) ? 1 : 0;
}

/*
 * NVC extension: net taps (rt/model.h).  A plugin listens, as a
 * receive-only end of a net, to what its receivers are given: fn is called
 * in line, once with the value when the tap is attached and then with each
 * new value, as
 *
 *    fn(user, time in fs, delta, value, size in bytes)
 *
 * It may only look, and taps are attached and removed from a VHPI
 * callback, not from inside a tap.  Each function returns the tap, to be
 * passed to nvc_vhpi_untap, or NULL.
 */

static rt_signal_t *tap_handle_signal(vhpiHandleT handle)
{
   c_vhpiObject *obj = from_handle(handle);
   if (obj == NULL)
      return NULL;

   c_objDecl *decl = is_objDecl(obj);
   if (decl != NULL)
      return vhpi_get_signal_objDecl(decl);

   c_prefixedName *pn = is_prefixedName(obj);
   if (pn != NULL)
      return vhpi_get_signal_prefixedName(pn);

   return NULL;
}

/*
 * The runtime signal of a port's implicit signal: which is 0 for 'driver,
 * 1 for 'other and 2 for 'receiver.  An implicit signal of a record type
 * is one signal for each field: field names it (NULL or "" for a scalar).
 */
static rt_signal_t *tap_implicit_signal(const char *inst, const char *port,
                                        int which, const char *field)
{
   static const int kinds[] = {
      IMPLICIT_DRIVER, IMPLICIT_OTHER, IMPLICIT_RECEIVER
   };
   if (which < 0 || which >= ARRAY_LEN(kinds) || inst == NULL || port == NULL)
      return NULL;

   vhpiHandleT ih = vhpi_handle_by_name(inst, NULL);
   if (ih == NULL)
      return NULL;

   c_vhpiObject *obj = from_handle(ih);
   c_abstractRegion *r = obj ? is_abstractRegion(obj) : NULL;
   rt_scope_t *scope = r ? vhpi_get_scope_abstractRegion(r) : NULL;
   if (scope == NULL)
      return NULL;

   char port_upper[256];
   size_t k = 0;
   for (; port[k] != '\0' && k < sizeof(port_upper) - 1; k++)
      port_upper[k] = toupper((unsigned char)port[k]);
   port_upper[k] = '\0';
   ident_t port_id = ident_new(port_upper);

   const bool scalar = (field == NULL || *field == '\0');

   tree_t block = r->tree;
   const int ndecls = tree_decls(block);
   for (int j = 0; j < ndecls; j++) {
      tree_t d = tree_decl(block, j);
      if (tree_kind(d) != T_IMPLICIT_SIGNAL
          || tree_subkind(d) != kinds[which] || !tree_has_value(d))
         continue;

      tree_t val = tree_value(d);
      if (tree_kind(val) != T_REF || !tree_has_ref(val)
          || tree_ident(tree_ref(val)) != port_id)
         continue;

      ident_t id = tree_ident(d);

      if (scalar) {
         for (int i = 0; i < scope->signals.count; i++) {
            tree_t w = scope->signals.items[i]->where;
            if (w == d || (w != NULL && tree_ident(w) == id))
               return scope->signals.items[i];
         }
         return NULL;
      }

      // A record: a child scope whose name ends with the signal's name,
      // with a signal for each field
      const char *want = istr(id);
      const size_t wl = strlen(want);
      for (int i = 0; i < scope->children.count; i++) {
         rt_scope_t *cs = scope->children.items[i];
         const char *cn = istr(cs->name);
         const size_t cl = strlen(cn);
         if (cl < wl || strcasecmp(cn + cl - wl, want) != 0)
            continue;

         for (int f = 0; f < cs->signals.count; f++) {
            tree_t w = cs->signals.items[f]->where;
            if (w != NULL && strcasecmp(istr(tree_ident(w)), field) == 0)
               return cs->signals.items[f];
         }
      }
      return NULL;
   }

   return NULL;
}

/* A signal: each event on it (what resolver code deposits to an 'other,
   the net solver's view for an endpoint, any other change).  The value
   is the signal's. */
DLLEXPORT
void *nvc_vhpi_tap_signal(vhpiHandleT signal, rt_tap_fn_t fn, void *user)
{
   vhpi_clear_error();

   rt_signal_t *s = tap_handle_signal(signal);
   if (s == NULL || fn == NULL)
      return NULL;

   return tap_signal(get_model(), s, fn, user);
}

/* The same for an implicit signal of the port of an instance, which has
   no handle: see tap_implicit_signal. */
DLLEXPORT
void *nvc_vhpi_tap_implicit(const vhpiCharT *inst, const vhpiCharT *port,
                            int which, const vhpiCharT *field,
                            rt_tap_fn_t fn, void *user)
{
   vhpi_clear_error();

   rt_signal_t *s = tap_implicit_signal((const char *)inst,
                                        (const char *)port, which,
                                        (const char *)field);
   if (s == NULL || fn == NULL)
      return NULL;

   return tap_signal(get_model(), s, fn, user);
}

/* The net solver's result for a whole net: that of which the signal is the
   member (elem: the element of a vector, or -1), or of which the port of
   an instance is an end (signal NULL).  The value is 4 bytes: the
   std_ulogic position, then the logic3ds value, strength and flags.  NULL
   if the solver does not have the net. */
DLLEXPORT
void *nvc_vhpi_tap_net(vhpiHandleT signal, int elem, const vhpiCharT *inst,
                       const vhpiCharT *port, rt_tap_fn_t fn, void *user)
{
   vhpi_clear_error();

   rt_signal_t *s = NULL;
   if (signal != NULL)
      s = tap_handle_signal(signal);
   else {
      // A 'driver of a record type is its fields: any of them names the net
      s = tap_implicit_signal((const char *)inst, (const char *)port, 0, NULL);
      if (s == NULL)
         s = tap_implicit_signal((const char *)inst, (const char *)port, 0,
                                 "VALUE");
      elem = -1;
   }

   if (s == NULL || fn == NULL)
      return NULL;

   return tap_net(get_model(), s, elem, fn, user);
}

DLLEXPORT
int nvc_vhpi_untap(void *tap)
{
   vhpi_clear_error();

   if (tap == NULL)
      return 1;

   tap_free(get_model(), tap);
   return 0;
}

void vhpi_call_foreign(vhpiHandleT handle, jit_scalar_t *args, tlab_t *tlab)
{
   c_vhpiObject *obj = from_handle(handle);
   if (obj == NULL)
      jit_msg(NULL, DIAG_FATAL, "called invalid foreign subprogram");

   c_foreignf *f = is_foreignf(obj);
   assert(f != NULL);

   void *orig_p0 = args[0].pointer;

   vhpi_context_t *c = vhpi_context();
   assert(c->args == NULL);
   c->args = args;
   c->tlab = tlab;

   // TODO: don't get/drop this every time?
   vhpiHandleT subp = internal_handle_for(&(f->decl->object));
   vhpiCbDataT data = {
      .obj = subp
   };
   (*f->data.execf)(&data);

   drop_handle(c, subp);
   c->args = NULL;
   c->tlab = NULL;

   if (f->decl->object.kind == vhpiFuncDeclK && args[0].pointer == orig_p0)
      jit_msg(NULL, DIAG_FATAL, "foreign function %s did not return a value",
              type_pp(tree_type(f->decl->tree)));
}

////////////////////////////////////////////////////////////////////////////
// NVC extension: a port's 'driver as it is scheduled.  When the design
// assigns p'driver <= v after d, the plugin learns v and now + d at once
// (not d later): the value as doubles, every scalar subelement in
// declaration order (reals as they are, integers and enumerations by
// value; an array of records element by element), the layout arena_pkg's
// fed_encode convention uses.  A record 'driver is a scope of field
// signals at run time (an array of records: one array signal per field),
// so one value is gathered from several signals; the pieces of one
// assignment are delivered together, when a transaction for a different
// time comes and at nvc_vhpi_sched_flush (the end of the deltas).

typedef void (*nvc_vhpi_sched_cb_t)(void *ctx, int64_t when, const double *v,
                                    int32_t n);

typedef struct {
   rt_signal_t *signal;
   uint8_t     *image;     // the signal's data as projected
   int          nelem;
   uint32_t    *eoff;      // byte offset of each element
   uint8_t     *esize;
} sched_leaf_t;

typedef struct {
   sched_leaf_t        *leaves;
   int                  nleaves;
   int                  nelem, maxelem;
   int                 *el_leaf;   // value element -> leaf, element there
   int                 *el_idx;
   uint8_t             *el_real;
   double              *flat;
   int64_t              pending;   // time of the gathered value, -1: none
   nvc_vhpi_sched_cb_t  cb;
   void                *ctx;
} sched_watch_t;

static sched_watch_t **sched_watches = NULL;
static int n_sched_watches = 0;

static bool sched_flatten(type_t t, uint8_t *real, int *n, int max)
{
   if (type_is_record(t)) {
      type_t base = type_base_recur(t);
      const int nf = type_fields(base);
      for (int i = 0; i < nf; i++)
         if (!sched_flatten(tree_type(type_field(base, i)), real, n, max))
            return false;
      return true;
   }
   else if (type_is_array(t)) {
      type_t elem = type_elem(t);
      const unsigned ew = type_width(elem), tw = type_width(t);
      if (ew == 0 || tw % ew != 0)
         return false;
      for (unsigned i = 0; i < tw / ew; i++)
         if (!sched_flatten(elem, real, n, max))
            return false;
      return true;
   }
   else if (type_is_scalar(t)) {
      if (*n >= max)
         return false;
      real[(*n)++] = type_is_real(t);
      return true;
   }
   return false;
}

static int sched_leaf(sched_watch_t *w, rt_signal_t *s)
{
   for (int i = 0; i < w->nleaves; i++)
      if (w->leaves[i].signal == s)
         return i;
   w->leaves = xrealloc_array(w->leaves, w->nleaves + 1, sizeof(sched_leaf_t));
   sched_leaf_t *l = &w->leaves[w->nleaves];
   l->signal = s;
   l->image = xmalloc(s->shared.size);
   memcpy(l->image, s->shared.data, s->shared.size);
   l->nelem = 0;
   for (rt_nexus_t *n = &s->nexus; n != NULL; n = n->chain)
      l->nelem += n->width;
   l->eoff = xcalloc_array(l->nelem + 1, sizeof(uint32_t));
   l->esize = xcalloc_array(l->nelem + 1, sizeof(uint8_t));
   int e = 0;
   for (rt_nexus_t *n = &s->nexus; n != NULL; n = n->chain)
      for (unsigned i = 0; i < n->width; i++, e++) {
         l->eoff[e] = n->offset + i * n->size;
         l->esize[e] = n->size;
      }
   return w->nleaves++;
}

static void sched_add(sched_watch_t *w, int leaf, int idx, bool real)
{
   if (w->nelem == w->maxelem) {
      w->maxelem = w->maxelem ? 2 * w->maxelem : 64;
      w->el_leaf = xrealloc_array(w->el_leaf, w->maxelem, sizeof(int));
      w->el_idx = xrealloc_array(w->el_idx, w->maxelem, sizeof(int));
      w->el_real = xrealloc_array(w->el_real, w->maxelem, sizeof(uint8_t));
   }
   w->el_leaf[w->nelem] = leaf;
   w->el_idx[w->nelem] = idx;
   w->el_real[w->nelem] = real;
   w->nelem++;
}

static bool sched_has_record(type_t t)
{
   while (type_is_array(t))
      t = type_elem(t);
   return type_is_record(t);
}

// The field `name` of a record at run time: a signal, or a child scope.
static void sched_field(rt_scope_t *sc, ident_t name, rt_signal_t **sig,
                        rt_scope_t **scope)
{
   *sig = NULL;
   *scope = NULL;
   for (int i = 0; i < sc->signals.count; i++) {
      tree_t where = sc->signals.items[i]->where;
      if (where != NULL && tree_ident(where) == name) {
         *sig = sc->signals.items[i];
         return;
      }
   }
   const char *want = istr(name);
   const size_t wl = strlen(want);
   for (int i = 0; i < sc->children.count; i++) {
      const char *cn = istr(sc->children.items[i]->name);
      const size_t cl = strlen(cn);
      if (cl >= wl && strcasecmp(cn + cl - wl, want) == 0
          && (cl == wl || cn[cl - wl - 1] == '.' || cn[cl - wl - 1] == ':')) {
         *scope = sc->children.items[i];
         return;
      }
   }
}

// Lay out a value of type t held by signal sig (a leaf: a scalar or an
// array of scalars) or scope sc (a record: a signal or scope per field; an
// array of records: a scope per element, "<name>(k)").
static bool sched_walk(sched_watch_t *w, type_t t, rt_signal_t *sig,
                       rt_scope_t *sc)
{
   if (sig != NULL) {
      uint8_t real[4096];
      int n = 0;
      if (!sched_flatten(t, real, &n, ARRAY_LEN(real)))
         return false;
      const int leaf = sched_leaf(w, sig);
      if (n > w->leaves[leaf].nelem)
         return false;
      for (int e = 0; e < n; e++)
         sched_add(w, leaf, e, real[e]);
      return true;
   }
   if (sc == NULL)
      return false;
   if (type_is_record(t)) {
      type_t base = type_base_recur(t);
      const int nf = type_fields(base);
      for (int i = 0; i < nf; i++) {
         tree_t f = type_field(base, i);
         rt_signal_t *fs;
         rt_scope_t *fc;
         sched_field(sc, tree_ident(f), &fs, &fc);
         if (!sched_walk(w, tree_type(f), fs, fc))
            return false;
      }
      return true;
   }
   if (type_is_array(t) && sched_has_record(t)) {
      type_t elem = type_elem(t);
      const unsigned ew = type_width(elem), tw = type_width(t);
      if (ew == 0 || tw % ew != 0 || sc->children.count != (int)(tw / ew))
         return false;
      for (int k = 0; k < sc->children.count; k++)
         if (!sched_walk(w, elem, NULL, sc->children.items[k]))
            return false;
      return true;
   }
   return false;
}

static void sched_deliver(sched_watch_t *w)
{
   if (w->pending < 0)
      return;
   for (int i = 0; i < w->nelem; i++) {
      const sched_leaf_t *l = &w->leaves[w->el_leaf[i]];
      const int e = w->el_idx[i];
      const uint8_t *p = l->image + l->eoff[e];
      double x = 0.0;
      if (w->el_real[i] && l->esize[e] == 8)
         memcpy(&x, p, 8);
      else if (w->el_real[i] && l->esize[e] == 4) {
         float f; memcpy(&f, p, 4); x = f;
      }
      else switch (l->esize[e]) {
         case 1: x = *(const uint8_t *)p; break;
         case 2: { int16_t v; memcpy(&v, p, 2); x = v; } break;
         case 4: { int32_t v; memcpy(&v, p, 4); x = v; } break;
         default: { int64_t v; memcpy(&v, p, 8); x = (double)v; } break;
         }
      w->flat[i] = x;
   }
   const int64_t when = w->pending;
   w->pending = -1;
   (*w->cb)(w->ctx, when, w->flat, w->nelem);
}

static void sched_hook(void *ctx, rt_signal_t *s, rt_nexus_t *n, int count,
                       const void *values, uint64_t when)
{
   sched_watch_t *w = ctx;
   if (w->pending >= 0 && (int64_t)when != w->pending)
      sched_deliver(w);
   sched_leaf_t *l = NULL;
   for (int i = 0; i < w->nleaves && l == NULL; i++)
      if (w->leaves[i].signal == s)
         l = &w->leaves[i];
   if (l == NULL)
      return;
   const uint8_t *vp = values;
   for (; count > 0 && n != NULL; n = n->chain) {
      const size_t nb = (size_t)n->width * n->size;
      if (n->offset + nb <= s->shared.size)
         memcpy(l->image + n->offset, vp, nb);
      vp += nb;
      count -= n->width;
   }
   w->pending = when;
}

// Watch instance inst_path's port `port`: cb gets each value scheduled on
// its 'driver.  Returns the number of doubles in a value, 0 if the port has
// no 'driver or its type cannot be laid out that way.
DLLEXPORT
int nvc_vhpi_sched_watch(const vhpiCharT *inst_path, const vhpiCharT *port,
                         nvc_vhpi_sched_cb_t cb, void *ctx)
{
   vhpi_clear_error();

   vhpiHandleT ih = vhpi_handle_by_name((const char *)inst_path, NULL);
   if (ih == NULL) return 0;
   c_vhpiObject *obj = from_handle(ih);
   if (obj == NULL) return 0;
   c_abstractRegion *r = is_abstractRegion(obj);
   if (r == NULL) return 0;
   rt_scope_t *scope = vhpi_get_scope_abstractRegion(r);
   if (scope == NULL) return 0;

   char up[256];
   size_t k = 0;
   for (; port[k] != '\0' && k < sizeof(up) - 1; k++)
      up[k] = toupper((unsigned char)port[k]);
   up[k] = '\0';
   ident_t port_id = ident_new(up);

   tree_t block = r->tree;
   const int ndecls = tree_decls(block);
   for (int j = 0; j < ndecls; j++) {
      tree_t d = tree_decl(block, j);
      if (tree_kind(d) != T_IMPLICIT_SIGNAL
          || tree_subkind(d) != IMPLICIT_DRIVER || !tree_has_value(d))
         continue;
      tree_t val = tree_value(d);
      if (tree_kind(val) != T_REF || !tree_has_ref(val)
          || tree_ident(tree_ref(val)) != port_id)
         continue;

      // the 'driver at run time: one signal, or a scope of field signals
      rt_signal_t *sig = find_signal(scope, d);
      rt_scope_t *sc = NULL;
      if (sig == NULL)
         sched_field(scope, tree_ident(d), &sig, &sc);

      sched_watch_t *w = xcalloc(sizeof(sched_watch_t));
      w->pending = -1;
      w->cb = cb;
      w->ctx = ctx;
      if (!sched_walk(w, tree_type(d), sig, sc) || w->nelem == 0) {
         for (int i = 0; i < w->nleaves; i++) {
            free(w->leaves[i].image);
            free(w->leaves[i].eoff);
            free(w->leaves[i].esize);
         }
         free(w->leaves); free(w->el_leaf); free(w->el_idx); free(w->el_real);
         free(w);
         return 0;
      }
      w->flat = xcalloc_array(w->nelem, sizeof(double));

      sched_watches = xrealloc_array(sched_watches, n_sched_watches + 1,
                                     sizeof(sched_watch_t *));
      sched_watches[n_sched_watches++] = w;
      for (int i = 0; i < w->nleaves; i++)
         model_add_sched_hook(w->leaves[i].signal, sched_hook, w);
      return w->nelem;
   }

   return 0;
}

// Deliver every gathered value now (the end of the deltas at this time).
DLLEXPORT
void nvc_vhpi_sched_flush(void)
{
   for (int i = 0; i < n_sched_watches; i++)
      sched_deliver(sched_watches[i]);
}
