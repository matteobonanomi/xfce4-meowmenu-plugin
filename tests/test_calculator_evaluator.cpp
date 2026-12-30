#include "calculator/calculator-evaluator.h"
#include "calculator/calculator-output.h"
#include <glib.h>
#include <glib/gstdio.h>

#include "support/glib-main-loop.h"
#include "support/temp-tree.h"
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

using namespace WhiskerMenu;

#ifndef MEOWMENU_CALCULATOR_STUB_PATH
#error "MEOWMENU_CALCULATOR_STUB_PATH must be defined"
#endif

namespace
{

using meowmenu_test::run_until;
using meowmenu_test::drain_for;
using State = CalculatorEvaluationState;
using Engine = CalculatorEngine;
std::string g_stub_dir;

void set_mode(const char* mode, const char* output = "4\n")
{
	g_setenv("MEOWMENU_CALCULATOR_STUB_MODE", mode, TRUE);
	g_setenv("MEOWMENU_CALCULATOR_STUB_OUTPUT", output, TRUE);
}

/* evaluate_and_wait:
 * @evaluator: live adapter borrowed through callback delivery.
 * @engine: engine under test.
 * @expression: input sent unchanged.
 * @decimals: fractional digit limit.
 * @generation: request ID echoed in the reply.
 *
 * Returns: the completed reply after dispatching the main context.
 */
CalculatorEvaluation evaluate_and_wait(CalculatorEvaluator& evaluator,
		Engine engine, const std::string& expression,
		int decimals = 4, unsigned int generation = 1)
{
	CalculatorEvaluation completed{};
	bool done = false;
	evaluator.evaluate(engine, expression, decimals, generation,
			[&](const CalculatorEvaluation& value)
			{
				completed = value;
				done = true;
			});
	g_assert_true(run_until([&]() { return done; }, 5000, "result"));
	return completed;
}

void test_success_and_bc_transport()
{
	set_mode("success");
	CalculatorEvaluator evaluator;
	const auto result = evaluate_and_wait(evaluator, Engine::Bc, "2+2", 4, 7);
	g_assert_true(result.state == State::Success);
	g_assert_cmpstr(result.value.c_str(), ==, "4");
	g_assert_cmpstr(result.expression.c_str(), ==, "2+2");
	g_assert_cmpint(result.maximum_decimals, ==, 4);
	g_assert_cmpuint(result.generation, ==, 7);
	std::string value;
	const char* large = "12345678901234567890.1";
	g_assert_true(calculator_normalize_output(large, 10, value));
	g_assert_cmpstr(value.c_str(), ==, large);
	g_assert_true(calculator_normalize_output("-1.2345", 3, value));
	g_assert_cmpstr(value.c_str(), ==, "-1.235");
	g_assert_true(calculator_normalize_output("99.5", 0, value));
	g_assert_cmpstr(value.c_str(), ==, "100");
}

/* test_empty_stdin_payload_completes:
 *
 * Sends a prepared empty stdin request below query classification. The child
 * must receive EOF promptly so failure, cancellation, and reaping can finish.
 */
void test_empty_stdin_payload_completes()
{
	set_mode("failure");
	CalculatorEvaluator evaluator;
	CalculatorEvaluation result{};
	bool done = false;
	const CalculatorEvaluationRequest request = { Engine::Bc,
			std::string(), g_stub_dir + G_DIR_SEPARATOR_S + "bc", std::string(),
			4, 11 };
	const gint64 start = g_get_monotonic_time();
	evaluator.evaluate_request(request,
			[&](const CalculatorEvaluation& value)
			{
				result = value;
				done = true;
			});
	g_assert_true(run_until([&]() { return done; }, 5000, "empty stdin"));
	const gint64 elapsed_ms = (g_get_monotonic_time() - start) / 1000;
	g_assert_true(result.state == State::Failed);
	g_assert_cmpuint(result.generation, ==, 11);
	g_assert_cmpint(elapsed_ms, <, 1000);
}

void test_direct_no_shell_transport()
{
	const auto sentinel = g_stub_dir + G_DIR_SEPARATOR_S + "shell-ran";
	g_remove(sentinel.c_str());
	set_mode("success");
	CalculatorEvaluator evaluator;
	const auto result = evaluate_and_wait(evaluator,
			Engine::Bc, "2+2; touch " + sentinel);
	g_assert_true(result.state == State::Success);
	g_assert_false(g_file_test(sentinel.c_str(), G_FILE_TEST_EXISTS));
	const auto bc = calculator_engine_argv(Engine::Bc, "/tmp/bc", "2+2", 4);
	g_assert_cmpuint(bc.size(), ==, 3);
	g_assert_cmpstr(bc.front().c_str(), ==, "/tmp/bc");
	g_assert_cmpstr(bc[1].c_str(), ==, "-q");
	g_assert_cmpstr(bc[2].c_str(), ==, "-l");
	const auto args = calculator_engine_argv(Engine::Qalculate,
			"/tmp/qalc", "2+2", 10);
	g_assert_cmpuint(args.size(), >=, 3);
	g_assert_cmpstr(args.front().c_str(), ==, "/tmp/qalc");
	g_assert_cmpstr(args[args.size() - 2].c_str(), ==, "--");
	g_assert_cmpstr(args.back().c_str(), ==, "2+2");
	const auto input = calculator_engine_stdin(Engine::Bc, "2+2", 4);
	g_assert_cmpstr(input.c_str(), ==, "scale=20\n2+2\n");
}

void test_failures()
{
	CalculatorEvaluator evaluator;
	for (const char* mode : {"failure", "stderr", "success"})
	{
		set_mode(mode, "not numeric\n");
		const auto result = evaluate_and_wait(evaluator, Engine::Bc, "2+2");
		g_assert_true(result.state == State::Failed);
	}
	std::string value;
	for (const char* bad : {"", "1\n2", "NaN", "inf", "1+2"})
		g_assert_false(calculator_normalize_output(bad, 4, value));
	const std::string nul("1\0", 2);
	g_assert_false(calculator_normalize_output(nul, 4, value));
	g_assert_false(calculator_normalize_output("1.0", 11, value));
}

void test_output_overflow()
{
	set_mode("overflow");
	CalculatorEvaluator evaluator;
	const auto result = evaluate_and_wait(evaluator, Engine::Bc, "2+2");
	g_assert_true(result.state == State::Failed);
}

void test_timeout()
{
	set_mode("delay");
	CalculatorEvaluator evaluator;
	const gint64 start = g_get_monotonic_time();
	const auto result = evaluate_and_wait(evaluator, Engine::Bc, "2+2");
	const gint64 elapsed_ms = (g_get_monotonic_time() - start) / 1000;
	g_assert_true(result.state == State::TimedOut);
	g_assert_cmpint(elapsed_ms, >=, 1800);
	g_assert_cmpint(elapsed_ms, <, 3500);
}

void test_replacement_cancels_previous()
{
	std::vector<CalculatorEvaluation> results;
	auto collect = [&](const CalculatorEvaluation& item)
	{
		results.push_back(item);
	};
	CalculatorEvaluator evaluator;
	set_mode("delay");
	evaluator.evaluate(Engine::Bc, "1+1", 4, 1, collect);
	set_mode("success");
	evaluator.evaluate(Engine::Bc, "2+2", 4, 2, collect);
	const auto both = [&]() { return results.size() == 2; };
	g_assert_true(run_until(both, 5000, "both generations"));
	if (results.front().generation == 2)
		std::swap(results.front(), results.back());
	g_assert_cmpuint(results.front().generation, ==, 1);
	g_assert_true(results.front().state == State::Cancelled);
	g_assert_cmpuint(results.back().generation, ==, 2);
	g_assert_true(results.back().state == State::Success);
	g_assert_cmpstr(results.back().value.c_str(), ==, "4");
}

void test_teardown_silences_callback()
{
	set_mode("delay");
	bool called = false;
	{
		CalculatorEvaluator evaluator;
		evaluator.evaluate(Engine::Bc, "2+2", 4, 1,
				[&](const CalculatorEvaluation&) { called = true; });
	}
	drain_for(300);
	g_assert_false(called);
}

void test_unavailable_and_invalid_input()
{
	CalculatorEvaluator evaluator;
	g_setenv("PATH", "/nonexistent", TRUE);
	const auto missing = evaluate_and_wait(evaluator, Engine::Bc, "2+2");
	g_assert_true(missing.state == State::Unavailable);
	g_setenv("PATH", g_stub_dir.c_str(), TRUE);
	std::string expr;
	g_assert_true(calculator_query_is_candidate(Engine::Bc, "=42", expr));
	g_assert_cmpstr(expr.c_str(), ==, "42");
	g_assert_false(calculator_query_is_candidate(Engine::Bc, "42", expr));
	g_assert_false(calculator_query_is_candidate(Engine::None,
			"2+2", expr));
	g_assert_true(calculator_query_is_candidate(Engine::Qalculate,
			"10 m to cm", expr));
	g_assert_true(calculator_query_is_safe(std::string(4096, '1')));
	g_assert_false(calculator_query_is_safe(std::string("a\0b", 3)));
	g_assert_false(calculator_query_is_safe(std::string(4097, '1')));
	const auto invalid = evaluate_and_wait(evaluator,
			Engine::Bc, "bad\ninput");
	g_assert_true(invalid.state == State::Failed);
}

}

int main(int argc, char** argv)
{
	g_test_init(&argc, &argv, nullptr);
	meowmenu_test::TemporaryTree stubs;
	g_assert_true(stubs.valid());
	meowmenu_test::EnvironmentScope environment({"PATH"});
	g_stub_dir = stubs.root();
	for (const char* name : {"bc", "qalc", "gcalccmd"})
	{
		const auto link = stubs.path(name);
		const int status = symlink(MEOWMENU_CALCULATOR_STUB_PATH, link.c_str());
		g_assert_cmpint(status, ==, 0);
	}
	g_setenv("PATH", g_stub_dir.c_str(), TRUE);
	g_test_add_func("/calculator/evaluator/success-bc-transport", test_success_and_bc_transport);
	g_test_add_func("/calculator/evaluator/empty-stdin-payload", test_empty_stdin_payload_completes);
	g_test_add_func("/calculator/evaluator/direct-no-shell", test_direct_no_shell_transport);
	g_test_add_func("/calculator/evaluator/failures", test_failures);
	g_test_add_func("/calculator/evaluator/overflow", test_output_overflow);
	g_test_add_func("/calculator/evaluator/timeout", test_timeout);
	g_test_add_func("/calculator/evaluator/replacement", test_replacement_cancels_previous);
	g_test_add_func("/calculator/evaluator/teardown", test_teardown_silences_callback);
	g_test_add_func("/calculator/evaluator/unavailable-invalid", test_unavailable_and_invalid_input);
	return g_test_run();
}
