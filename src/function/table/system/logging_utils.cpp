#include "duckdb/function/table/system_functions.hpp"

#include "duckdb/catalog/catalog_entry/collate_catalog_entry.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/function/table_function.hpp"
#include "duckdb/logging/log_manager.hpp"
#include "duckdb/logging/logging.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/main/config.hpp"
#include "duckdb/main/database.hpp"
#include "duckdb/storage/buffer/buffer_log.hpp"

namespace duckdb {
/* @note buffer pool의 block lifecycle 모니터링을 위한 로그를 파일로 출력하기 위한 table func
 * DuckDB 내부 가이드라인(pragma_functions.cpp:127)에 따라 CALL enable_buffer_logging(...) 형태로 구현
 */
class EnableBufferLoggingBindData : public TableFunctionData {
public:
    EnableBufferLoggingBindData() {
    }
	
    case_insensitive_map_t<Value> storage_config;
	LogConfig config;
	vector<string> log_types_to_set;
};

static unique_ptr<FunctionData> BindEnableBufferLogging(ClientContext &context, TableFunctionBindInput &input,
                                                        vector<LogicalType> &return_types, vector<string> &names) {
	auto result = make_uniq<EnableBufferLoggingBindData>();

	for (const auto &param : input.named_parameters) {
		auto key = StringUtil::Lower(param.first);
		if (key == "storage_path") {
			result->storage_config["path"] = param.second;
		} else {
			throw InvalidInputException("enable_buffer_logging: unknown named parameter: %s", param.first.c_str());
		}
	}

	result->config.storage = LogConfig::BUFFER_STORAGE_NAME;

	return_types.emplace_back(LogicalType::BOOLEAN);
	names.emplace_back("Success");

	return std::move(result);
}

static void EnableBufferLogging(ClientContext &context, TableFunctionInput &data, DataChunk &output) {
	auto bind_data = data.bind_data->Cast<EnableBufferLoggingBindData>();

	DUCKDB_LOG_WARNING(context, "The buffer logging custom settings have been changed so you may lose duckdb default loggings.")

	auto &log_manager = context.db->GetLogManager();

    /* @note manager가 관리하는 storage를 BufferLogStorage로 변경 */
	log_manager.SetConfig(*context.db, bind_data.config);

	if (bind_data.log_types_to_set.empty()) {
		log_manager.SetEnableLogging(true);
		log_manager.SetLogMode(LogMode::LEVEL_ONLY);
	} else {
		log_manager.SetEnableStructuredLoggers(bind_data.log_types_to_set);
	}

    /* @note storage_path가 지정된 경우, 파일 경로 반영 */
	if (!bind_data.storage_config.empty()) {
		log_manager.UpdateLogStorageConfig(*context.db, bind_data.storage_config);

		auto it = bind_data.storage_config.find("path");
		if (it != bind_data.storage_config.end()) {
			SetBufLogFile(it->second.ToString().c_str());
			DBConfig::GetConfig(*context.db).SetOptionByName(EnableBufferLoggingSetting::Name,
			                                                 Value::BOOLEAN(true));
		}
	}

}

/* @note enable_buffer_logging 테이블 함수 정의
 * src/function/pragma/pragma_functions.cpp:127-129
 */
void EnableBufferLoggingFun::RegisterFunction(BuiltinFunctions &set) {
	auto enable_fun = TableFunction("enable_buffer_logging", {}, EnableBufferLogging, BindEnableBufferLogging, nullptr, nullptr);

    /* @note storage_path named parameter 선언 */
	enable_fun.named_parameters.emplace("storage_path", LogicalType::VARCHAR);
	set.AddFunction(enable_fun);
}

class EnableLoggingBindData : public TableFunctionData {
public:
	EnableLoggingBindData() {
	}

	case_insensitive_map_t<Value> storage_config;
	LogConfig config;
	vector<string> log_types_to_set;
};

static void EnableLogging(ClientContext &context, TableFunctionInput &data, DataChunk &output) {
	auto bind_data = data.bind_data->Cast<EnableLoggingBindData>();

	DUCKDB_LOG_WARNING(context, "The logging settings have been changed so you may lose warnings printed in the CLI.\n"
	                            "To continue printing warnings to the console, set storage='shell_log_storage'.\n"
	                            "For more info see https://duckdb.org/docs/stable/operations_manual/logging/overview.")

	auto &log_manager = context.db->GetLogManager();

	// Apply the config generated from the input
	log_manager.SetConfig(*context.db, bind_data.config);

	if (bind_data.log_types_to_set.empty()) {
		log_manager.SetEnableLogging(true);
		log_manager.SetLogMode(LogMode::LEVEL_ONLY);
	} else {
		log_manager.SetEnableStructuredLoggers(bind_data.log_types_to_set);
	}

	if (!bind_data.storage_config.empty()) {
		log_manager.UpdateLogStorageConfig(*context.db, bind_data.storage_config);
	}
}

static unique_ptr<FunctionData> BindEnableLogging(ClientContext &context, TableFunctionBindInput &input,
                                                  vector<LogicalType> &return_types, vector<string> &names) {
	if (input.inputs.size() > 1) {
		throw InvalidInputException("EnableLogging: expected 0 or 1 parameter");
	}

	auto result = make_uniq<EnableLoggingBindData>();

	bool storage_isset = false;
	bool storage_path_isset = false;

	for (const auto &param : input.named_parameters) {
		auto key = StringUtil::Lower(param.first);
		if (key == "level") {
			result->config.level = EnumUtil::FromString<LogLevel>(param.second.ToString());
		} else if (key == "storage") {
			storage_isset = true;
			result->config.storage = param.second.ToString();
		} else if (key == "storage_config") {
			if (param.second.type().id() != LogicalTypeId::STRUCT) {
				throw InvalidInputException("EnableLogging: storage_config must be a struct");
			}
			auto &children = StructValue::GetChildren(param.second);
			for (idx_t i = 0; i < children.size(); i++) {
				result->storage_config[StructType::GetChildName(param.second.type(), i)] = children[i];
			}
		} else if (key == "storage_path") {
			storage_path_isset = true;
			result->storage_config["path"] = param.second;
		} else if (key == "storage_normalize") {
			result->storage_config["normalize"] = param.second;
		} else if (key == "storage_buffer_size") {
			result->storage_config["buffer_size"] = param.second;
		} else {
			throw InvalidInputException("EnableLogging: unknown named parameter: %s", param.first.c_str());
		}
	}

	// This will implicitly set the log storage if the storage_path param is set and the storage is omitted
	if (!storage_isset && storage_path_isset) {
		result->config.storage = LogConfig::FILE_STORAGE_NAME;
	}

	// Process positional params
	if (!input.inputs.empty()) {
		if (input.inputs[0].type() == LogicalType::VARCHAR) {
			result->log_types_to_set.push_back(input.inputs[0].GetValue<string>());
		} else if (input.inputs[0].type() == LogicalType::LIST(LogicalType::VARCHAR)) {
			for (const auto &child : ListValue::GetChildren(input.inputs[0])) {
				result->log_types_to_set.push_back(child.GetValue<string>());
			}
		} else {
			throw BinderException("Unexpected type positional parameter to enable_logging");
		}
	}

	return_types.emplace_back(LogicalType::BOOLEAN);
	names.emplace_back("Success");

	return std::move(result);
}

//! Reset the logmanager to the defaults
static void DisableLogging(ClientContext &context, TableFunctionInput &data, DataChunk &output) {
	context.db->GetLogManager().SetEnableLogging(false);
}

//! Truncate the current log storage
static void TruncateLogs(ClientContext &context, TableFunctionInput &data, DataChunk &output) {
	context.db->GetLogManager().TruncateLogStorage();
}

static unique_ptr<FunctionData> BindDisableLogging(ClientContext &context, TableFunctionBindInput &input,
                                                   vector<LogicalType> &return_types, vector<string> &names) {
	return_types.emplace_back(LogicalType::BOOLEAN);
	names.emplace_back("Success");

	return std::move(make_uniq<EnableLoggingBindData>());
}

static unique_ptr<FunctionData> BindTruncateLogs(ClientContext &context, TableFunctionBindInput &input,
                                                 vector<LogicalType> &return_types, vector<string> &names) {
	return_types.emplace_back(LogicalType::BOOLEAN);
	names.emplace_back("Success");

	return make_uniq<EnableLoggingBindData>();
}

void EnableLoggingFun::RegisterFunction(BuiltinFunctions &set) {
	auto enable_fun = TableFunction("enable_logging", {}, EnableLogging, BindEnableLogging, nullptr, nullptr);

	// Base config
	enable_fun.named_parameters.emplace("level", LogicalType::VARCHAR);
	enable_fun.named_parameters.emplace("storage", LogicalType::VARCHAR);
	enable_fun.named_parameters.emplace("storage_config", LogicalType::ANY);

	// Config that is forwarded to the storage_config struct as syntactic sugar
	enable_fun.named_parameters.emplace("storage_path", LogicalType::VARCHAR);
	enable_fun.named_parameters.emplace("storage_normalize", LogicalType::BOOLEAN);
	enable_fun.named_parameters.emplace("storage_buffer_size", LogicalType::UBIGINT);

	enable_fun.varargs = LogicalType::ANY;
	set.AddFunction(enable_fun);

	auto disable_fun = TableFunction("disable_logging", {}, DisableLogging, BindDisableLogging, nullptr, nullptr);
	set.AddFunction(disable_fun);

	auto truncate_fun = TableFunction("truncate_duckdb_logs", {}, TruncateLogs, BindTruncateLogs, nullptr, nullptr);
	set.AddFunction(truncate_fun);
}

} // namespace duckdb
