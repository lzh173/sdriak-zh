#pragma once
#include "G_calculate.h"
#include <algorithm>
#include <cmath>
using namespace std;

int G_calculate::expintpow_solution(int v_subscript) {
	int vec = 0;
	int g = 0;

	vec = ((int64_t)v_subscript * 100 ) >>24;  // / 0.0001;
	vec = vec < 1 ? 1 : vec;

	g= (m_int_value1[vec - 1]);
	return g;
}

int G_calculate::subexp_solution(int v_subscript) {

	int vec = 0;
	int g = 0;

	vec = ((int64_t)v_subscript * 100) >> 24;  // / 0.0001;
	vec = vec < 1 ? 1 : vec;
	g = (m_expsub_value1[vec - 1]);
	return g;
}

// Gain 0.003^(1-pp) * Gh1^pp, all in Q14. Gh1 and pp are taken in steps of 0.01.
int G_calculate::Gvalue_solution(int Gh1_subscript,int pp_subscript) {
	const int gh1 = min(Gh1_subscript * 100 >> 14, 6999) + 1;
	const int pp = max(pp_subscript * 100 >> 14, 1);
	const double logRatio = std::log(gh1 * (1 / 0.3));	// Gh1 / 0.003
	return (int)(16384 * 0.003 * std::exp(pp * 0.01 * logRatio) + 0.5);
}
