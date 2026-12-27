#ifndef BLOCK_TYPE_SUPPORTS_FMU_BLOCK_FACTORY_H
#define BLOCK_TYPE_SUPPORTS_FMU_BLOCK_FACTORY_H

#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>

#include <PySysLinkBase/ConfigurationValue.h>
#include <PySysLinkBase/IBlockEventsHandler.h>
#include <PySysLinkBase/IBlockFactory.h>

#include "FMUDefinition.h"
#include "SimulationBlockFMUCoSimulation.h"
#include "SimulationBlockFMUModelExchange.h"

namespace BlockTypeSupports::BasicFMUSupport
{
    class BlockFactoryFMU : public PySysLinkBase::IBlockFactory
    {
    private:
        std::mutex definitionsMutex;
        std::map<std::string, std::shared_ptr<const FMUDefinition>> definitions;

        std::shared_ptr<const FMUDefinition> GetDefinition(const std::string& fmuPath)
        {
            std::lock_guard<std::mutex> lock(this->definitionsMutex);
            auto definition = this->definitions.find(fmuPath);
            if (definition == this->definitions.end())
            {
                definition = this->definitions.emplace(fmuPath, std::make_shared<FMUDefinition>(fmuPath)).first;
            }
            return definition->second;
        }

        static FMUInterfaceType GetInterfaceType(const std::map<std::string, PySysLinkBase::ConfigurationValue>& configuration, const FMUDefinition& definition)
        {
            const std::string name = configuration.count("InterfaceType") ? PySysLinkBase::ConfigurationValueManager::TryGetConfigurationValue<std::string>("InterfaceType", configuration) : "Automatic";
            const bool hasCoSimulation = definition.HasInterfaceType(FMUInterfaceType::CoSimulation);
            const bool hasModelExchange = definition.HasInterfaceType(FMUInterfaceType::ModelExchange);
            if (name == "Automatic")
            {
                if (!hasCoSimulation && !hasModelExchange)
                {
                    throw std::invalid_argument("The FMU has neither Co-Simulation nor Model Exchange");
                }
                return hasCoSimulation ? FMUInterfaceType::CoSimulation : FMUInterfaceType::ModelExchange;
            }
            if (name == "CoSimulation")
            {
                if (!hasCoSimulation)
                {
                    throw std::invalid_argument("The FMU does not have Co-Simulation");
                }
                return FMUInterfaceType::CoSimulation;
            }
            if (name == "ModelExchange")
            {
                if (!hasModelExchange)
                {
                    throw std::invalid_argument("The FMU does not have Model Exchange");
                }
                return FMUInterfaceType::ModelExchange;
            }
            throw std::invalid_argument("InterfaceType must be Automatic, CoSimulation or ModelExchange, but it is " + name);
        }

    public:
        explicit BlockFactoryFMU(const std::map<std::string, PySysLinkBase::ConfigurationValue>&) {}

        std::shared_ptr<PySysLinkBase::ISimulationBlock> CreateBlock(std::map<std::string, PySysLinkBase::ConfigurationValue> blockConfiguration,
                                                                     std::shared_ptr<PySysLinkBase::IBlockEventsHandler> eventHandler) override
        {
            const auto fmuPath = PySysLinkBase::ConfigurationValueManager::TryGetConfigurationValue<std::string>("FMUPath", blockConfiguration);
            const auto definition = this->GetDefinition(fmuPath);
            if (GetInterfaceType(blockConfiguration, *definition) == FMUInterfaceType::ModelExchange)
            {
                return std::make_shared<SimulationBlockFMUModelExchange>(definition, blockConfiguration, eventHandler);
            }
            return std::make_shared<SimulationBlockFMUCoSimulation>(definition, blockConfiguration, eventHandler);
        }
    };
} // namespace BlockTypeSupports::BasicFMUSupport

#endif /* BLOCK_TYPE_SUPPORTS_FMU_BLOCK_FACTORY_H */
