// Metadata scans for diagnostics. Kept out of il2cpp.cc so a binary that never scans does not import these calls.

#include <il2cpp/il2cpp.h>

#include <string>

namespace il2cpp
{
std::vector<Il2CppClass*> AllClasses()
{
  std::vector<Il2CppClass*> classes;
  auto*                     domain     = il2cpp_domain_get();
  size_t                    count      = 0;
  const auto**              assemblies = domain ? il2cpp_domain_get_assemblies(domain, &count) : nullptr;
  for (size_t i = 0; assemblies && i < count; ++i) {
    const auto* image = il2cpp_assembly_get_image(assemblies[i]);
    if (!image)
      continue;
    const auto classes_in_image = il2cpp_image_get_class_count(image);
    for (size_t j = 0; j < classes_in_image; ++j)
      if (const auto* klass = il2cpp_image_get_class(image, j))
        classes.push_back(const_cast<Il2CppClass*>(klass));
  }
  return classes;
}

Il2CppObject* StaticProperty(Il2CppClass* klass, std::string_view name)
{
  if (!klass)
    return nullptr;
  const auto* property = il2cpp_class_get_property_from_name(klass, std::string(name).c_str());
  const auto* getter   = property ? il2cpp_property_get_get_method(const_cast<PropertyInfo*>(property)) : nullptr;
  if (!getter || getter->parameters_count != 0 || !(getter->flags & METHOD_ATTRIBUTE_STATIC))
    return nullptr;
  const auto* returned = il2cpp_class_from_type(getter->return_type);
  if (!returned || il2cpp_class_is_valuetype(returned))
    return nullptr;
  // The runtime runs the class constructor before the getter and hands back any managed exception.
  return detail::InvokeBoxed(getter, nullptr, nullptr);
}
} // namespace il2cpp
