/*
 * tests.h
 *
 *  Created on: 22.01.2017
 *      Author: hoene
 */

#ifndef TESTS_H_
#define TESTS_H_

#include <CUnit/Basic.h>
#include <CUnit/CUnit.h>

void test_coordinates();

void test_nsearch();

void test_check();

void test_check_data();

void test_lookup();

void test_neighbors();

void test_interpolate();

void test_resample();

void test_loudness();

void test_minphase();

void test_cache();

void test_shared_reuse();

void test_shared_isolation();

void test_shared_different_source();

void test_shared_independent_queries();

void test_shared_data_reuse();

void test_shared_compat();

void test_easy();

void test_easy_open();

void test_easy_nonorm();

void test_user_defined_variable();

#endif /* TESTS_H_ */
