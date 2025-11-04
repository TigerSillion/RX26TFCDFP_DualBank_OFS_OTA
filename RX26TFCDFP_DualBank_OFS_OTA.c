/*
* Copyright (c) 2006(2025) Renesas Electronics Corporation and/or its affiliates
*
* SPDX-License-Identifier: BSD-3-Clause
*/
/***********************************************************************/
/*                                                                     */
/*  FILE        :Main.c or Main.cpp                                    */
/*  DESCRIPTION :Main Program                                          */
/*  CPU TYPE    :                                                      */
/*                                                                     */
/*  History     : 1.00  (2006-10-31)                                   */
/*              : 1.00A (2025-04-11)                                   */
/*                                                                     */
/*  NOTE:THIS IS A TYPICAL EXAMPLE.                                    */
/*                                                                     */
/***********************************************************************/
//#include "typedefine.h"
#ifdef __cplusplus
//#include <ios>                        // Remove the comment when you use ios
//_SINT ios_base::Init::init_cnt;       // Remove the comment when you use ios
#endif
#include "r_smc_entry.h"
#include "r_flash_rx_if.h"
#include "r_flash_rx_config.h"



void main(void);
#ifdef __cplusplus
extern "C" {
void abort(void);
}
#endif

void main(void)
{
    flash_err_t err;
    uint32_t    i;
    err = R_FLASH_Open();
    if (err != FLASH_SUCCESS)
    while(1)
    {
    	i++;
    }
    
    clrpsw_i();
    flash_LVD0_IWDT_DualMode_set();
    flash_IDCODE_set();
    setpsw_i();
    
    while(1)
    {
    	i++;
    }

}

#ifdef __cplusplus
void abort(void)
{

}
#endif
