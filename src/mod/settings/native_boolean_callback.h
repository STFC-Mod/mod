#pragma once

#include <cstddef>
#include <il2cpp-class-internals.h>
#include <il2cpp-object-internals.h>
#include <il2cpp-tabledefs.h>
#include <type_traits>
#include <utility>

namespace mod_settings
{
// Process-lifetime schema, owned by the registration, not a settings page. The
// donor supplies only matching reflection metadata; every executable path is
// replaced. Never modify a MethodInfo owned by IL2CPP. Results and parameters
// may be bool, int, float or Il2CppString* (results only).
template <typename Result, typename... Args> class NativeCallback
{
public:
  using Function                                   = Result (*)(Il2CppObject*, Args..., const MethodInfo*);
  NativeCallback()                                 = default;
  NativeCallback(const NativeCallback&)            = delete;
  NativeCallback& operator=(const NativeCallback&) = delete;
  bool            Initialize(const MethodInfo* schema, Function callback)
  {
    if (initialized_ || !schema || !callback || schema->is_generic || schema->is_inflated
        || schema->has_full_generic_sharing_signature || (schema->flags & METHOD_ATTRIBUTE_STATIC)
        || (schema->flags & METHOD_ATTRIBUTE_VIRTUAL) || schema->parameters_count != sizeof...(Args))
      return false;
    if (!schema->return_type || schema->return_type->byref)
      return false;
    if (!Matches<Result>(schema->return_type, true))
      return false;
    const Il2CppTypeEnum kinds[] = {Kind<Args>()..., IL2CPP_TYPE_END};
    for (std::size_t i = 0; i < sizeof...(Args); ++i)
      if (!schema->parameters || !schema->parameters[i] || schema->parameters[i]->byref
          || schema->parameters[i]->type != kinds[i])
        return false;
    method_                      = *schema;
    method_.methodPointer        = reinterpret_cast<Il2CppMethodPointer>(callback);
    method_.virtualMethodPointer = method_.methodPointer;
    method_.invoker_method       = Invoke;
    initialized_                 = true;
    return true;
  }
  const MethodInfo* method() const
  { return initialized_ ? &method_ : nullptr; }
  bool Owns(const Il2CppDelegate* callback) const
  {
    const auto* info = method();
    return callback && info && callback->target && callback->method == info
           && callback->method_ptr == info->methodPointer && callback->invoke_impl == info->methodPointer
           && callback->invoke_impl_this == callback->target;
  }

private:
  // The IL2CPP type a C++ callback type stands for: bool, Int32 (also an Int32-backed enum result), Single or String.
  template <typename T> static constexpr Il2CppTypeEnum Kind()
  {
    if constexpr (std::is_same_v<T, bool>)
      return IL2CPP_TYPE_BOOLEAN;
    else if constexpr (std::is_same_v<T, int>)
      return IL2CPP_TYPE_I4;
    else if constexpr (std::is_same_v<T, float>)
      return IL2CPP_TYPE_R4;
    else {
      static_assert(std::is_same_v<T, Il2CppString*>, "Expected bool, int, float or Il2CppString*");
      return IL2CPP_TYPE_STRING;
    }
  }
  template <typename T> static bool Matches(const Il2CppType* type, bool result)
  {
    if (!type || type->byref)
      return false;
    if constexpr (std::is_void_v<T>)
      return type->type == IL2CPP_TYPE_VOID;
    else if constexpr (std::is_same_v<T, int>)
      // Enum users additionally validate the Int32 backing type in the adapter.
      return type->type == IL2CPP_TYPE_I4 || (result && type->type == IL2CPP_TYPE_VALUETYPE);
    else
      return type->type == Kind<T>();
  }
  template <std::size_t... I>
  static void Call(const MethodInfo* method, void* object, void** args, void* result, std::index_sequence<I...>)
  {
    auto callback = reinterpret_cast<Function>(method->methodPointer);
    if constexpr (std::is_void_v<Result>)
      callback(static_cast<Il2CppObject*>(object), *static_cast<Args*>(args[I])..., method);
    else
      *static_cast<Result*>(result) =
          callback(static_cast<Il2CppObject*>(object), *static_cast<Args*>(args[I])..., method);
  }
  static void Invoke(Il2CppMethodPointer, const MethodInfo* method, void* object, void** args, void* result)
  { Call(method, object, args, result, std::index_sequence_for<Args...>{}); }
  MethodInfo method_{};
  bool       initialized_ = false;
};
} // namespace mod_settings
