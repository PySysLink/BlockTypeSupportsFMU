#ifndef BLOCK_TYPE_SUPPORTS_FMU_INSTANCE_FMI1_H
#define BLOCK_TYPE_SUPPORTS_FMU_INSTANCE_FMI1_H

#include <fmilib.h>

#include <cmath>
#include <cstdlib>

#include "FMUInstance.h"

namespace BlockTypeSupports::BasicFMUSupport
{
    class FMUInstanceFmi1 : public FMUInstance
    {
    private:
        fmi1_import_t* fmu = nullptr;
        bool isLibraryLoaded = false;
        FMUEventInfo initialEventInfo;
        bool isInitialEventInfoPending = false;

        static void Logger(fmi1_component_t, fmi1_string_t instanceName, fmi1_status_t status, fmi1_string_t, fmi1_string_t message, ...)
        {
            va_list arguments;
            va_start(arguments, message);
            LogMessage(status, instanceName ? instanceName : "", FormatMessage(message, arguments));
            va_end(arguments);
        }

        static double GetStartValue(fmi1_import_variable_t* variable)
        {
            if (!fmi1_import_get_variable_has_start(variable))
            {
                return 0.0;
            }
            switch (fmi1_import_get_variable_base_type(variable))
            {
                case fmi1_base_type_real: return fmi1_import_get_real_variable_start(fmi1_import_get_variable_as_real(variable));
                case fmi1_base_type_int: return fmi1_import_get_integer_variable_start(fmi1_import_get_variable_as_integer(variable));
                case fmi1_base_type_bool: return fmi1_import_get_boolean_variable_start(fmi1_import_get_variable_as_boolean(variable)) ? 1.0 : 0.0;
                case fmi1_base_type_enum: return fmi1_import_get_enum_variable_start(fmi1_import_get_variable_as_enum(variable));
                default: return 0.0;
            }
        }

        static FMUCausality GetCausality(fmi1_import_variable_t* variable)
        {
            switch (fmi1_import_get_causality(variable))
            {
                case fmi1_causality_enu_input: return FMUCausality::Input;
                case fmi1_causality_enu_output: return FMUCausality::Output;
                default: break;
            }
            // The parameters without a start value are calculated by the FMU
            return fmi1_import_get_variability(variable) == fmi1_variability_enu_parameter && fmi1_import_get_variable_has_start(variable)
                       ? FMUCausality::Parameter : FMUCausality::Other;
        }

        void ReadVariables()
        {
            auto* variableList = fmi1_import_get_variable_list(this->fmu);
            for (std::size_t i = 0; i < fmi1_import_get_variable_list_size(variableList); i++)
            {
                auto* variable = fmi1_import_get_variable(variableList, static_cast<unsigned int>(i));
                FMUVariable description;
                description.name = fmi1_import_get_variable_name(variable);
                description.valueReference = fmi1_import_get_variable_vr(variable);
                description.baseType = fmi1_import_get_variable_base_type(variable);
                description.causality = GetCausality(variable);
                description.isNumeric = description.baseType != fmi1_base_type_str;
                description.isContinuous = description.baseType == fmi1_base_type_real && fmi1_import_get_variability(variable) == fmi1_variability_enu_continuous;
                description.isNegated = fmi1_import_get_variable_alias_kind(variable) == fmi1_variable_is_negated_alias;
                description.startValue = GetStartValue(variable);
                if (description.causality == FMUCausality::Output)
                {
                    // It has all the inputs when the FMU does not declare the dependencies
                    if (auto* dependencies = fmi1_import_get_direct_dependency(this->fmu, variable))
                    {
                        for (std::size_t j = 0; j < fmi1_import_get_variable_list_size(dependencies); j++)
                        {
                            description.directInputs.push_back(fmi1_import_get_variable_name(fmi1_import_get_variable(dependencies, static_cast<unsigned int>(j))));
                        }
                        fmi1_import_free_variable_list(dependencies);
                        description.areDirectInputsKnown = true;
                    }
                }
                this->variables.emplace(description.name, description);
            }
            fmi1_import_free_variable_list(variableList);
        }

        static FMUEventInfo ConvertEventInfo(const fmi1_event_info_t& eventInfo)
        {
            FMUEventInfo result;
            result.isUpdateNeeded = !eventInfo.iterationConverged;
            result.isTerminateRequested = eventInfo.terminateSimulation;
            if (eventInfo.upcomingTimeEvent)
            {
                result.nextEventTime = eventInfo.nextEventTime;
            }
            return result;
        }

        void Release()
        {
            if (this->isInstantiated)
            {
                const bool isCoSimulation = this->interfaceType == FMUInterfaceType::CoSimulation;
                if (this->isInitialized && !this->hasFailed)
                {
                    isCoSimulation ? fmi1_import_terminate_slave(this->fmu) : fmi1_import_terminate(this->fmu);
                }
                isCoSimulation ? fmi1_import_free_slave_instance(this->fmu) : fmi1_import_free_model_instance(this->fmu);
            }
            if (this->isLibraryLoaded)
            {
                fmi1_import_destroy_dllfmu(this->fmu);
            }
            fmi1_import_free(this->fmu);
        }

    protected:
        double GetRawValue(const FMUVariable& variable) override
        {
            const std::string operation = "get the variable " + variable.name;
            const fmi1_value_reference_t valueReference = variable.valueReference;
            if (variable.baseType == fmi1_base_type_real)
            {
                fmi1_real_t value = 0.0;
                this->CheckStatus(fmi1_import_get_real(this->fmu, &valueReference, 1, &value), operation);
                return value;
            }
            if (variable.baseType == fmi1_base_type_bool)
            {
                fmi1_boolean_t value = fmi1_false;
                this->CheckStatus(fmi1_import_get_boolean(this->fmu, &valueReference, 1, &value), operation);
                return value ? 1.0 : 0.0;
            }
            fmi1_integer_t value = 0;
            this->CheckStatus(fmi1_import_get_integer(this->fmu, &valueReference, 1, &value), operation);
            return value;
        }

        void SetRawValue(const FMUVariable& variable, double value) override
        {
            const std::string operation = "set the variable " + variable.name;
            const fmi1_value_reference_t valueReference = variable.valueReference;
            if (variable.baseType == fmi1_base_type_real)
            {
                this->CheckStatus(fmi1_import_set_real(this->fmu, &valueReference, 1, &value), operation);
            }
            else if (variable.baseType == fmi1_base_type_bool)
            {
                const fmi1_boolean_t booleanValue = value != 0.0 ? fmi1_true : fmi1_false;
                this->CheckStatus(fmi1_import_set_boolean(this->fmu, &valueReference, 1, &booleanValue), operation);
            }
            else
            {
                const fmi1_integer_t integerValue = static_cast<fmi1_integer_t>(std::lround(value));
                this->CheckStatus(fmi1_import_set_integer(this->fmu, &valueReference, 1, &integerValue), operation);
            }
        }

    public:
        static std::vector<FMUInterfaceType> GetInterfaceTypes(fmi_import_context_t* context, const std::string& unpackedPath)
        {
            auto* description = fmi1_import_parse_xml(context, unpackedPath.c_str());
            if (description == nullptr)
            {
                throw std::runtime_error("Could not read the model description of the FMU");
            }
            const auto kind = fmi1_import_get_fmu_kind(description);
            fmi1_import_free(description);
            if (kind == fmi1_fmu_kind_enu_me)
            {
                return {FMUInterfaceType::ModelExchange};
            }
            return {FMUInterfaceType::CoSimulation};
        }

        FMUInstanceFmi1(fmi_import_context_t* context, const std::string& unpackedPath, const std::string& instanceName, FMUInterfaceType interfaceType)
            : FMUInstance(interfaceType)
        {
            this->fmu = fmi1_import_parse_xml(context, unpackedPath.c_str());
            if (this->fmu == nullptr)
            {
                throw std::runtime_error("Could not read the model description of the FMU");
            }
            try
            {
                this->ReadVariables();
                this->continuousStateNumber = fmi1_import_get_number_of_continuous_states(this->fmu);
                this->eventIndicatorNumber = fmi1_import_get_number_of_event_indicators(this->fmu);

                fmi1_callback_functions_t callbacks{Logger, std::calloc, std::free, nullptr};
                if (fmi1_import_create_dllfmu(this->fmu, callbacks, 0) != jm_status_success)
                {
                    throw std::runtime_error("Could not load the library of the FMU");
                }
                this->isLibraryLoaded = true;

                const auto status = interfaceType == FMUInterfaceType::CoSimulation
                    ? fmi1_import_instantiate_slave(this->fmu, instanceName.c_str(), nullptr, nullptr, 0.0, fmi1_false, fmi1_false)
                    : fmi1_import_instantiate_model(this->fmu, instanceName.c_str());
                if (status != jm_status_success)
                {
                    throw std::runtime_error("Could not instantiate the FMU");
                }
                this->isInstantiated = true;
            }
            catch (...)
            {
                this->Release();
                throw;
            }
        }

        ~FMUInstanceFmi1() override
        {
            this->Release();
        }

        void Initialize(double startTime, const std::vector<std::pair<FMUVariable, double>>& startValues) override
        {
            if (this->interfaceType == FMUInterfaceType::ModelExchange)
            {
                this->SetTime(startTime);
            }
            for (const auto& [variable, value] : startValues)
            {
                this->SetValue(variable, value);
            }

            if (this->interfaceType == FMUInterfaceType::CoSimulation)
            {
                this->CheckStatus(fmi1_import_initialize_slave(this->fmu, startTime, fmi1_false, 0.0), "initialize");
            }
            else
            {
                // The initialization already does the first event update
                fmi1_event_info_t eventInfo{};
                this->CheckStatus(fmi1_import_initialize(this->fmu, fmi1_false, 0.0, &eventInfo), "initialize");
                this->initialEventInfo = ConvertEventInfo(eventInfo);
                this->isInitialEventInfoPending = true;
            }
            this->isInitialized = true;
        }

        bool DoStep(double currentTime, double stepSize) override
        {
            this->CheckStatus(fmi1_import_do_step(this->fmu, currentTime, stepSize, fmi1_true), "do a step");
            return false;
        }

        void SetTime(double time) override
        {
            this->CheckStatus(fmi1_import_set_time(this->fmu, time), "set the time");
        }

        std::vector<double> GetContinuousStates() override
        {
            std::vector<double> states(this->continuousStateNumber);
            this->CheckStatus(fmi1_import_get_continuous_states(this->fmu, states.data(), states.size()), "get the continuous states");
            return states;
        }

        void SetContinuousStates(const std::vector<double>& states) override
        {
            this->CheckStatus(fmi1_import_set_continuous_states(this->fmu, states.data(), states.size()), "set the continuous states");
        }

        std::vector<double> GetDerivatives() override
        {
            std::vector<double> derivatives(this->continuousStateNumber);
            this->CheckStatus(fmi1_import_get_derivatives(this->fmu, derivatives.data(), derivatives.size()), "get the derivatives");
            return derivatives;
        }

        std::vector<double> GetEventIndicators() override
        {
            std::vector<double> indicators(this->eventIndicatorNumber);
            this->CheckStatus(fmi1_import_get_event_indicators(this->fmu, indicators.data(), indicators.size()), "get the event indicators");
            return indicators;
        }

        void CompletedIntegratorStep(bool& isEventNeeded, bool& isTerminateRequested) override
        {
            fmi1_boolean_t callEventUpdate = fmi1_false;
            this->CheckStatus(fmi1_import_completed_integrator_step(this->fmu, &callEventUpdate), "complete the integrator step");
            isEventNeeded = callEventUpdate;
            isTerminateRequested = false;
        }

        // FMI 1.0 has no modes, everything is done in the event update
        void EnterEventMode() override {}
        void EnterContinuousTimeMode() override {}

        FMUEventInfo UpdateDiscreteStates() override
        {
            if (this->isInitialEventInfoPending)
            {
                this->isInitialEventInfoPending = false;
                return this->initialEventInfo;
            }
            fmi1_event_info_t eventInfo{};
            this->CheckStatus(fmi1_import_eventUpdate(this->fmu, fmi1_false, &eventInfo), "update the discrete states");
            return ConvertEventInfo(eventInfo);
        }
    };
} // namespace BlockTypeSupports::BasicFMUSupport

#endif /* BLOCK_TYPE_SUPPORTS_FMU_INSTANCE_FMI1_H */
