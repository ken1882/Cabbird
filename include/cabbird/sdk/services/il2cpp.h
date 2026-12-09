#pragma once
#include "cabbird/sdk/base.h"
#include <stdbool.h>

#define CABBIRD_IL2CPP_SERVICE_V1_ID "cabbird.unity.il2cpp"
#define CABBIRD_IL2CPP_SERVICE_V1_VERSION 1u
#define CABBIRD_IL2CPP_SERVICE_V2_ID CABBIRD_IL2CPP_SERVICE_V1_ID
#define CABBIRD_IL2CPP_SERVICE_V2_VERSION 2u

/* Opaque identities only; no engine structure layouts are public. C++ aliases
 * share the host runtime facade's existing opaque types, not its implementation. */
#ifdef __cplusplus
namespace cabbird::il2cpp {
struct Il2CppObject;
struct Il2CppClass;
struct Il2CppDomain;
struct Il2CppAssembly;
struct Il2CppImage;
struct Il2CppType;
struct FieldInfo;
struct MethodInfo;
}
typedef cabbird::il2cpp::Il2CppObject CabbirdIl2CppObjectV1;
typedef cabbird::il2cpp::Il2CppClass CabbirdIl2CppClassV1;
typedef cabbird::il2cpp::Il2CppDomain CabbirdIl2CppDomainV1;
typedef cabbird::il2cpp::Il2CppAssembly CabbirdIl2CppAssemblyV1;
typedef cabbird::il2cpp::Il2CppImage CabbirdIl2CppImageV1;
typedef cabbird::il2cpp::Il2CppType CabbirdIl2CppTypeV1;
typedef cabbird::il2cpp::FieldInfo CabbirdFieldInfoV1;
typedef cabbird::il2cpp::MethodInfo CabbirdMethodInfoV1;
typedef char16_t CabbirdIl2CppCharV1;
extern "C" {
#else
typedef struct CabbirdIl2CppObjectV1 CabbirdIl2CppObjectV1;
typedef struct CabbirdIl2CppClassV1 CabbirdIl2CppClassV1;
typedef struct CabbirdIl2CppDomainV1 CabbirdIl2CppDomainV1;
typedef struct CabbirdIl2CppAssemblyV1 CabbirdIl2CppAssemblyV1;
typedef struct CabbirdIl2CppImageV1 CabbirdIl2CppImageV1;
typedef struct CabbirdIl2CppTypeV1 CabbirdIl2CppTypeV1;
typedef struct CabbirdFieldInfoV1 CabbirdFieldInfoV1;
typedef struct CabbirdMethodInfoV1 CabbirdMethodInfoV1;
typedef uint16_t CabbirdIl2CppCharV1;
#endif
typedef void* CabbirdIl2CppGCHandleV1;

/* Borrowed only for the synchronous with_runtime callback. Never retain the
 * table or invoke its entries from render/lifecycle threads. Object references
 * kept after the callback require a GC handle. Metadata handles are runtime-owned.
 * This is an invocation capability, NOT a read-only grant or a native sandbox. */
typedef struct CabbirdIl2CppApiV1 {
    uint32_t struct_size;
    uint32_t api_version;
    CabbirdIl2CppDomainV1* (CABBIRD_CALL *il2cpp_domain_get)();
    const CabbirdIl2CppAssemblyV1** (CABBIRD_CALL *il2cpp_domain_get_assemblies)(const CabbirdIl2CppDomainV1*, size_t*);
    CabbirdIl2CppImageV1* (CABBIRD_CALL *il2cpp_assembly_get_image)(const CabbirdIl2CppAssemblyV1*);
    const char* (CABBIRD_CALL *il2cpp_image_get_name)(const CabbirdIl2CppImageV1*);
    CabbirdIl2CppClassV1* (CABBIRD_CALL *il2cpp_class_from_name)(const CabbirdIl2CppImageV1*, const char*, const char*);
    CabbirdIl2CppClassV1* (CABBIRD_CALL *il2cpp_class_get_parent)(CabbirdIl2CppClassV1*);
    CabbirdIl2CppTypeV1* (CABBIRD_CALL *il2cpp_class_get_type)(CabbirdIl2CppClassV1*);
    CabbirdFieldInfoV1* (CABBIRD_CALL *il2cpp_class_get_field_from_name)(CabbirdIl2CppClassV1*, const char*);
    const CabbirdMethodInfoV1* (CABBIRD_CALL *il2cpp_class_get_method_from_name)(CabbirdIl2CppClassV1*, const char*, int);
    bool (CABBIRD_CALL *il2cpp_class_is_assignable_from)(CabbirdIl2CppClassV1*, CabbirdIl2CppClassV1*);
    CabbirdIl2CppTypeV1* (CABBIRD_CALL *il2cpp_field_get_type)(CabbirdFieldInfoV1*);
    void (CABBIRD_CALL *il2cpp_field_get_value)(CabbirdIl2CppObjectV1*, CabbirdFieldInfoV1*, void*);
    const CabbirdIl2CppTypeV1* (CABBIRD_CALL *il2cpp_method_get_param)(const CabbirdMethodInfoV1*, uint32_t);
    const char* (CABBIRD_CALL *il2cpp_type_get_name)(const CabbirdIl2CppTypeV1*);
    CabbirdIl2CppObjectV1* (CABBIRD_CALL *il2cpp_type_get_object)(const CabbirdIl2CppTypeV1*);
    CabbirdIl2CppClassV1* (CABBIRD_CALL *il2cpp_object_get_class)(CabbirdIl2CppObjectV1*);
    CabbirdIl2CppObjectV1* (CABBIRD_CALL *il2cpp_runtime_invoke)(const CabbirdMethodInfoV1*, void*, void**, CabbirdIl2CppObjectV1**);
    void* (CABBIRD_CALL *il2cpp_object_unbox)(CabbirdIl2CppObjectV1*);
    CabbirdIl2CppObjectV1* (CABBIRD_CALL *il2cpp_string_new)(const char*);
    int32_t (CABBIRD_CALL *il2cpp_string_length)(CabbirdIl2CppObjectV1*);
    CabbirdIl2CppCharV1* (CABBIRD_CALL *il2cpp_string_chars)(CabbirdIl2CppObjectV1*);
    uint32_t (CABBIRD_CALL *il2cpp_array_length)(CabbirdIl2CppObjectV1*);
    int32_t (CABBIRD_CALL *il2cpp_array_object_header_size)();
    CabbirdIl2CppGCHandleV1 (CABBIRD_CALL *il2cpp_gchandle_new)(CabbirdIl2CppObjectV1*, bool);
    CabbirdIl2CppObjectV1* (CABBIRD_CALL *il2cpp_gchandle_get_target)(CabbirdIl2CppGCHandleV1);
    void (CABBIRD_CALL *il2cpp_gchandle_free)(CabbirdIl2CppGCHandleV1);
    void (CABBIRD_CALL *il2cpp_free)(void*);
    const CabbirdMethodInfoV1* (CABBIRD_CALL *il2cpp_class_get_methods)(CabbirdIl2CppClassV1*, void**);
    const char* (CABBIRD_CALL *il2cpp_method_get_name)(const CabbirdMethodInfoV1*);
    uint32_t (CABBIRD_CALL *il2cpp_method_get_param_count)(const CabbirdMethodInfoV1*);
    void (CABBIRD_CALL *il2cpp_field_static_get_value)(CabbirdFieldInfoV1*, void*);
    uint32_t (CABBIRD_CALL *il2cpp_field_get_flags)(CabbirdFieldInfoV1*);
    const CabbirdIl2CppTypeV1* (CABBIRD_CALL *il2cpp_method_get_return_type)(const CabbirdMethodInfoV1*);
    uint32_t (CABBIRD_CALL *il2cpp_method_get_flags)(const CabbirdMethodInfoV1*, uint32_t*);
} CabbirdIl2CppApiV1;

typedef CabbirdStatusV1 (CABBIRD_CALL *CabbirdIl2CppCallbackV1)(
    void* user, const CabbirdIl2CppApiV1* api);

typedef struct CabbirdIl2CppServiceV1 {
    uint32_t struct_size;
    uint32_t service_version;
    void* user;
    /* Synchronous, from on_update or a registered Game stop cleanup within the
     * observed game frame. Matching only the OS thread ID is insufficient. The host
     * reuses cabbird::il2cpp initialization/ThreadScope. Never dispatches or waits. */
    CabbirdStatusV1 (CABBIRD_CALL *with_runtime)(
        void* user, CabbirdIl2CppCallbackV1 callback, void* callback_user);
    /* GC cleanup only; usable in on_stop after callbacks have drained. The caller
     * supplies valid, distinct handles it owns and clears them after success.
     * No Unity methods are invoked here. */
    CabbirdStatusV1 (CABBIRD_CALL *release_handles)(
        void* user, const CabbirdIl2CppGCHandleV1* handles, size_t count);
} CabbirdIl2CppServiceV1;
/* V2 is a separate table. V1 stays byte-for-byte unchanged. Borrow only during
 * with_runtime; managed references retained after the callback require GC handles.
 * Field setters follow IL2CPP: direct object pointer for references, address of
 * native storage for primitive/value fields. Metadata and value sizes must match.
 * A successful V2 admission guarantees all V1 and V2 function entries are non-null,
 * including the V1 introspection tail (class_get_methods, method_get_name,
 * method_get_param_count, field_static_get_value, field_get_flags,
 * method_get_return_type and method_get_flags). V1 keeps its optional tail policy. */
typedef struct CabbirdIl2CppApiV2 {
    uint32_t struct_size;
    uint32_t api_version;
    CabbirdIl2CppApiV1 v1;
    CabbirdIl2CppObjectV1* (CABBIRD_CALL *il2cpp_object_new)(CabbirdIl2CppClassV1*);
    void (CABBIRD_CALL *il2cpp_field_set_value)(CabbirdIl2CppObjectV1*, CabbirdFieldInfoV1*, void*);
    CabbirdIl2CppObjectV1* (CABBIRD_CALL *il2cpp_array_new)(CabbirdIl2CppClassV1*, size_t);
    bool (CABBIRD_CALL *il2cpp_class_is_valuetype)(const CabbirdIl2CppClassV1*);
    bool (CABBIRD_CALL *il2cpp_class_is_enum)(const CabbirdIl2CppClassV1*);
    int32_t (CABBIRD_CALL *il2cpp_class_value_size)(CabbirdIl2CppClassV1*, uint32_t*);
    int32_t (CABBIRD_CALL *il2cpp_class_instance_size)(CabbirdIl2CppClassV1*);
    CabbirdIl2CppClassV1* (CABBIRD_CALL *il2cpp_class_from_type)(const CabbirdIl2CppTypeV1*);
    const char* (CABBIRD_CALL *il2cpp_class_get_name)(CabbirdIl2CppClassV1*);
    const char* (CABBIRD_CALL *il2cpp_class_get_namespace)(CabbirdIl2CppClassV1*);
    size_t (CABBIRD_CALL *il2cpp_field_get_offset)(CabbirdFieldInfoV1*);
    CabbirdIl2CppClassV1* (CABBIRD_CALL *il2cpp_method_get_class)(const CabbirdMethodInfoV1*);
    bool (CABBIRD_CALL *il2cpp_type_is_byref)(const CabbirdIl2CppTypeV1*);
    const CabbirdMethodInfoV1* (CABBIRD_CALL *il2cpp_object_get_virtual_method)(CabbirdIl2CppObjectV1*, const CabbirdMethodInfoV1*);
    CabbirdIl2CppObjectV1* (CABBIRD_CALL *il2cpp_string_new_len)(const char*, uint32_t);
    size_t (CABBIRD_CALL *il2cpp_image_get_class_count)(const CabbirdIl2CppImageV1*);
    CabbirdIl2CppClassV1* (CABBIRD_CALL *il2cpp_image_get_class)(const CabbirdIl2CppImageV1*, size_t);
    CabbirdIl2CppClassV1* (CABBIRD_CALL *il2cpp_class_get_element_class)(CabbirdIl2CppClassV1*);
} CabbirdIl2CppApiV2;

typedef CabbirdStatusV1 (CABBIRD_CALL *CabbirdIl2CppCallbackV2)(void* user, const CabbirdIl2CppApiV2* api);

typedef struct CabbirdIl2CppServiceV2 {
    uint32_t struct_size;
    uint32_t service_version;
    void* user;
    /* Prefix is binary-compatible with CabbirdIl2CppServiceV1. */
    CabbirdStatusV1 (CABBIRD_CALL *with_runtime)(void* user, CabbirdIl2CppCallbackV1 callback, void* callback_user);
    CabbirdStatusV1 (CABBIRD_CALL *release_handles)(void* user, const CabbirdIl2CppGCHandleV1* handles, size_t count);
    CabbirdStatusV1 (CABBIRD_CALL *with_runtime_v2)(void* user, CabbirdIl2CppCallbackV2 callback, void* callback_user);
} CabbirdIl2CppServiceV2;

#ifdef __cplusplus
}
#endif
