#ifndef BLOCK_TYPE_SUPPORTS_FMU_INSTANCE_H
#define BLOCK_TYPE_SUPPORTS_FMU_INSTANCE_H

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "LoggerInstance.h"

namespace BlockTypeSupports::BasicFMUSupport
{
    enum class FMUInterfaceType
    {
        CoSimulation,
        ModelExchange
    };

    enum class FMUCausality
    {
        Parameter,
        Input,
        Output,
        Other
    };

    struct FMUVariable
    {
        std::string name;
        unsigned int valueReference = 0;
        int baseType = 0; // Base type enum of the FMI version of the FMU
        FMUCausality causality = FMUCausality::Other;
        bool isNumeric = false; // Scalar real, integer, boolean or enumeration
        bool isContinuous = false;
        bool isNegated = false; // FMI 1.0 alias of another variable, with the opposite sign
        double startValue = 0.0;

        // Only for the outputs. Inputs that can change the output without a step in between.
        bool areDirectInputsKnown = false;
        std::vector<std::string> directInputs = {};
    };

    struct FMUEventInfo
    {
        bool isUpdateNeeded = false;
        bool isTerminateRequested = false;
        double nextEventTime = std::numeric_limits<double>::infinity();
    };

    // One instance of an FMU, with the same interface for all the FMI versions. The values of the variables are doubles
    // whatever their type is, because it is the type of the signals of the block.
    class FMUInstance
    {
    protected:
        std::map<std::string, FMUVariable> variables;
        std::size_t continuousStateNumber = 0;
        std::size_t eventIndicatorNumber = 0;
        FMUInterfaceType interfaceType;

        bool isInstantiated = false;
        bool isInitialized = false;
        bool hasFailed = false;

        explicit FMUInstance(FMUInterfaceType interfaceType) : interfaceType(interfaceType) {}

        // The status codes are ordered from less to more serious in all the versions: ok, warning, discard, error, fatal
        void CheckStatus(int status, const std::string& operation)
        {
            if (status == 0)
            {
                return;
            }
            if (status == 1)
            {
                LoggerInstance::GetLogger()->warn("The FMU returned a warning when trying to {}", operation);
                return;
            }
            this->hasFailed = true;
            throw std::runtime_error("The FMU failed to " + operation);
        }

        // Several names can have the same value reference
        std::vector<std::string> GetInputNames(const std::function<bool(const FMUVariable&)>& condition) const
        {
            std::vector<std::string> names;
            for (const auto& [name, variable] : this->variables)
            {
                if (variable.causality == FMUCausality::Input && condition(variable))
                {
                    names.push_back(name);
                }
            }
            return names;
        }

        static void LogMessage(int status, const std::string& instanceName, const std::string& message)
        {
            const auto level = status == 0 ? spdlog::level::debug : status == 1 ? spdlog::level::warn : spdlog::level::err;
            LoggerInstance::GetLogger()->log(level, "FMU {}: {}", instanceName, message);
        }

        // The FMI 1.0 and 2.0 messages have arguments, like printf
        static std::string FormatMessage(const char* message, va_list arguments)
        {
            va_list argumentsForSize;
            va_copy(argumentsForSize, arguments);
            const int size = std::vsnprintf(nullptr, 0, message, argumentsForSize);
            va_end(argumentsForSize);
            if (size < 0)
            {
                return message;
            }
            std::vector<char> buffer(size + 1);
            std::vsnprintf(buffer.data(), buffer.size(), message, arguments);
            return std::string(buffer.data());
        }

        virtual double GetRawValue(const FMUVariable& variable) = 0;
        virtual void SetRawValue(const FMUVariable& variable, double value) = 0;

    public:
        virtual ~FMUInstance() = default;
        FMUInstance(const FMUInstance&) = delete;
        FMUInstance& operator=(const FMUInstance&) = delete;

        const FMUVariable& GetVariable(const std::string& name, FMUCausality causality) const
        {
            const auto variable = this->variables.find(name);
            if (variable == this->variables.end())
            {
                throw std::invalid_argument("FMU variable not found: " + name);
            }
            if (variable->second.causality != causality)
            {
                const std::string expected = causality == FMUCausality::Input ? "an input" : causality == FMUCausality::Output ? "an output" : "a parameter";
                throw std::invalid_argument("The FMU variable " + name + " is not " + expected);
            }
            if (!variable->second.isNumeric)
            {
                throw std::invalid_argument("The FMU variable " + name + " is an array or it has no numeric type, which is not supported");
            }
            return variable->second;
        }

        std::size_t GetContinuousStateNumber() const { return this->continuousStateNumber; }
        std::size_t GetEventIndicatorNumber() const { return this->eventIndicatorNumber; }

        double GetValue(const FMUVariable& variable)
        {
            const double value = this->GetRawValue(variable);
            return variable.isNegated ? -value : value;
        }

        void SetValue(const FMUVariable& variable, double value)
        {
            this->SetRawValue(variable, variable.isNegated ? -value : value);
        }

        // For Model Exchange, the FMU is left waiting for the first UpdateDiscreteStates
        virtual void Initialize(double startTime, const std::vector<std::pair<FMUVariable, double>>& startValues) = 0;

        // Co-Simulation. Returns true if the FMU asks to end the simulation.
        virtual bool DoStep(double currentTime, double stepSize) = 0;

        // Model Exchange
        virtual void SetTime(double time) = 0;
        virtual std::vector<double> GetContinuousStates() = 0;
        virtual void SetContinuousStates(const std::vector<double>& states) = 0;
        virtual std::vector<double> GetDerivatives() = 0;
        virtual std::vector<double> GetEventIndicators() = 0;
        virtual void CompletedIntegratorStep(bool& isEventNeeded, bool& isTerminateRequested) = 0;
        virtual void EnterEventMode() = 0;
        virtual FMUEventInfo UpdateDiscreteStates() = 0;
        virtual void EnterContinuousTimeMode() = 0;
    };
} // namespace BlockTypeSupports::BasicFMUSupport

#endif /* BLOCK_TYPE_SUPPORTS_FMU_INSTANCE_H */
