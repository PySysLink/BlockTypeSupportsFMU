#ifndef BLOCK_TYPE_SUPPORTS_FMU_DEFINITION_H
#define BLOCK_TYPE_SUPPORTS_FMU_DEFINITION_H

#include <fmilib.h>

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "FMUInstance.h"
#include "FMUInstanceFmi1.h"
#include "FMUInstanceFmi2.h"
#include "FMUInstanceFmi3.h"
#include "LoggerInstance.h"

namespace BlockTypeSupports::BasicFMUSupport
{
    // An FMU file, unpacked in a temporary directory. All the blocks that use the file share it, so it has to live longer
    // than their instances.
    class FMUDefinition
    {
    private:
        jm_callbacks callbacks{};
        fmi_import_context_t* context = nullptr;
        char* unpackedPath = nullptr;
        fmi_version_enu_t version = fmi_version_unknown_enu;
        std::vector<FMUInterfaceType> interfaceTypes;

        static void LibraryLogger(jm_callbacks*, jm_string module, jm_log_level_enu_t level, jm_string message)
        {
            const auto logLevel = level <= jm_log_level_error ? spdlog::level::err : level == jm_log_level_warning ? spdlog::level::warn : spdlog::level::debug;
            LoggerInstance::GetLogger()->log(logLevel, "[{}] {}", module, message);
        }

        std::vector<FMUInterfaceType> ReadInterfaceTypes()
        {
            switch (this->version)
            {
                case fmi_version_1_enu: return FMUInstanceFmi1::GetInterfaceTypes(this->context, this->unpackedPath);
                case fmi_version_2_0_enu: return FMUInstanceFmi2::GetInterfaceTypes(this->context, this->unpackedPath);
                case fmi_version_3_0_enu: return FMUInstanceFmi3::GetInterfaceTypes(this->context, this->unpackedPath);
                default: throw std::runtime_error("The file is not an FMU, or its FMI version is not supported");
            }
        }

        void Release()
        {
            if (this->unpackedPath != nullptr)
            {
                fmi_import_rmdir(&this->callbacks, this->unpackedPath);
                this->callbacks.free(this->unpackedPath);
            }
            if (this->context != nullptr)
            {
                fmi_import_free_context(this->context);
            }
        }

    public:
        explicit FMUDefinition(const std::string& fmuPath)
        {
            this->callbacks.malloc = std::malloc;
            this->callbacks.calloc = std::calloc;
            this->callbacks.realloc = std::realloc;
            this->callbacks.free = std::free;
            this->callbacks.logger = LibraryLogger;
            this->callbacks.log_level = jm_log_level_warning;

            try
            {
                this->context = fmi_import_allocate_context(&this->callbacks);
                if (this->context == nullptr)
                {
                    throw std::runtime_error("Could not allocate the FMI import context");
                }
                this->unpackedPath = fmi_import_mk_temp_dir(&this->callbacks, nullptr, nullptr);
                if (this->unpackedPath == nullptr)
                {
                    throw std::runtime_error("Could not create a directory to extract the FMU");
                }
                this->version = fmi_import_get_fmi_version(this->context, fmuPath.c_str(), this->unpackedPath);
                this->interfaceTypes = this->ReadInterfaceTypes();
            }
            catch (const std::exception& e)
            {
                this->Release();
                throw std::runtime_error("Could not open the FMU " + fmuPath + ": " + e.what());
            }
        }

        ~FMUDefinition()
        {
            this->Release();
        }

        FMUDefinition(const FMUDefinition&) = delete;
        FMUDefinition& operator=(const FMUDefinition&) = delete;

        bool HasInterfaceType(FMUInterfaceType interfaceType) const
        {
            return std::find(this->interfaceTypes.begin(), this->interfaceTypes.end(), interfaceType) != this->interfaceTypes.end();
        }

        std::unique_ptr<FMUInstance> CreateInstance(const std::string& instanceName, FMUInterfaceType interfaceType) const
        {
            switch (this->version)
            {
                case fmi_version_1_enu: return std::make_unique<FMUInstanceFmi1>(this->context, this->unpackedPath, instanceName, interfaceType);
                case fmi_version_2_0_enu: return std::make_unique<FMUInstanceFmi2>(this->context, this->unpackedPath, instanceName, interfaceType);
                default: return std::make_unique<FMUInstanceFmi3>(this->context, this->unpackedPath, instanceName, interfaceType);
            }
        }
    };
} // namespace BlockTypeSupports::BasicFMUSupport

#endif /* BLOCK_TYPE_SUPPORTS_FMU_DEFINITION_H */
