// Copyright (c) 2014-2024, The Monero Project
// 
// All rights reserved.
// 
// Redistribution and use in source and binary forms, with or without modification, are
// permitted provided that the following conditions are met:
// 
// 1. Redistributions of source code must retain the above copyright notice, this list of
//    conditions and the following disclaimer.
// 
// 2. Redistributions in binary form must reproduce the above copyright notice, this list
//    of conditions and the following disclaimer in the documentation and/or other
//    materials provided with the distribution.
// 
// 3. Neither the name of the copyright holder nor the names of its contributors may be
//    used to endorse or promote products derived from this software without specific
//    prior written permission.
// 
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY
// EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL
// THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
// PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT,
// STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF
// THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
// 
// Parts of this file are originally copyright (c) 2012-2013 The Cryptonote developers

#include "gtest/gtest.h"

#include "wallet/api/wallet2_api.h"
#include "wallet/wallet2.h"
#include "include_base_utils.h"
#include "common/util.h"

#include <boost/chrono/chrono.hpp>
#include <boost/filesystem.hpp>
#include <boost/algorithm/string.hpp>
#include <boost/asio.hpp>
#include <boost/date_time/posix_time/posix_time.hpp>
#include <boost/thread/condition_variable.hpp>
#include <boost/thread/mutex.hpp>
#include <boost/thread/thread.hpp>

#include <iostream>
#include <fstream>
#include <cstring>
#include <vector>
#include <atomic>
#include <functional>


using namespace std;

namespace Consts
{


// TODO: get rid of hardcoded paths

const char * WALLET_NAME = "testwallet";
const char * WALLET_NAME_COPY = "testwallet_copy";
const char * WALLET_NAME_WITH_DIR = "walletdir/testwallet_test";
const char * WALLET_NAME_WITH_DIR_NON_WRITABLE = "not_a_directory/testwallet_test";
const char * WALLET_PASS = "password";
const char * WALLET_PASS2 = "password22";
const char * WALLET_LANG = "English";

std::string WALLETS_ROOT_DIR = "/var/veylorah/testnet_pvt";
std::string TESTNET_WALLET1_NAME;
std::string TESTNET_WALLET2_NAME;
std::string TESTNET_WALLET3_NAME;
std::string TESTNET_WALLET4_NAME;
std::string TESTNET_WALLET5_NAME;
std::string TESTNET_WALLET6_NAME;

const char * TESTNET_WALLET_PASS = "";

std::string CURRENT_SRC_WALLET;
std::string CURRENT_DST_WALLET;

const uint64_t AMOUNT_10XMR =  10000000000000L;
const uint64_t AMOUNT_5XMR  =  5000000000000L;
const uint64_t AMOUNT_1XMR  =  1000000000000L;

const std::string PAYMENT_ID_EMPTY = "";

std::string DAEMON_ADDRESS;
Veylorah::NetworkType WALLET_NETWORK_TYPE = Veylorah::NetworkType::MAINNET;
std::string RING_DATABASE_DIR;


}



using namespace Consts;

static void configure_wallet(Veylorah::Wallet *wallet)
{
    if (!wallet)
        return;
    wallet->allowMismatchedDaemonVersion(true);
    wallet->setRefreshFromBlockHeight(1);
    if (!RING_DATABASE_DIR.empty())
        wallet->setRingDatabase(RING_DATABASE_DIR);
}

static bool init_wallet(Veylorah::Wallet *wallet, const std::string &daemon_address)
{
    configure_wallet(wallet);
    if (!wallet || !wallet->init(daemon_address, 0))
        return false;
    // init() applies the new-wallet fast-sync height, so restore the fixture's
    // explicit height afterwards to scan its pre-mined funding outputs.
    wallet->setRefreshFromBlockHeight(1);
    return true;
}

static bool init_wallet(Veylorah::Wallet *wallet)
{
    return init_wallet(wallet, DAEMON_ADDRESS);
}

struct Utils
{
    static void deleteWallet(const std::string & walletname)
    {
        std::cout << "** deleting wallet: " << walletname << std::endl;
        boost::filesystem::remove(walletname);
        boost::filesystem::remove(walletname + ".address.txt");
        boost::filesystem::remove(walletname + ".keys");
    }

    static void deleteDir(const std::string &path)
    {
        std::cout << "** removing dir recursively: " << path  << std::endl;
        boost::filesystem::remove_all(path);
    }

    static void print_transaction(Veylorah::TransactionInfo * t)
    {

        std::cout << "d: "
                  << (t->direction() == Veylorah::TransactionInfo::Direction_In ? "in" : "out")
                  << ", pe: " << (t->isPending() ? "true" : "false")
                  << ", bh: " << t->blockHeight()
                  << ", a: " << Veylorah::Wallet::displayAmount(t->amount())
                  << ", f: " << Veylorah::Wallet::displayAmount(t->fee())
                  << ", h: " << t->hash()
                  << ", pid: " << t->paymentId()
                  << std::endl;
    }

    static std::string get_wallet_address(const std::string &filename, const std::string &password)
    {
        Veylorah::WalletManager *wmgr = Veylorah::WalletManagerFactory::getWalletManager();
        Veylorah::Wallet * w = wmgr->openWallet(filename, password, WALLET_NETWORK_TYPE);
        std::string result = w->mainAddress();
        wmgr->closeWallet(w);
        return result;
    }
};


struct WalletManagerTest : public testing::Test
{
    Veylorah::WalletManager * wmgr;


    WalletManagerTest()
    {
        std::cout << __FUNCTION__ << std::endl;
        wmgr = Veylorah::WalletManagerFactory::getWalletManager();
        // Veylorah::WalletManagerFactory::setLogLevel(Veylorah::WalletManagerFactory::LogLevel_4);
        Utils::deleteWallet(WALLET_NAME);
        Utils::deleteDir(boost::filesystem::path(WALLET_NAME_WITH_DIR).parent_path().string());
        Utils::deleteDir(boost::filesystem::path(WALLET_NAME_WITH_DIR_NON_WRITABLE).parent_path().string());
    }


    ~WalletManagerTest()
    {
        std::cout << __FUNCTION__ << std::endl;
        //deleteWallet(WALLET_NAME);
    }

};

static int generate_test_wallets()
{
    boost::filesystem::create_directories(WALLETS_ROOT_DIR);
    Veylorah::WalletManager *wmgr = Veylorah::WalletManagerFactory::getWalletManager();
    std::string miner_address;
    std::string pulse_miner_address;

    for (int i = 1; i <= 6; ++i)
    {
        const std::string wallet_name = WALLETS_ROOT_DIR + "/wallet_0" + std::to_string(i) + ".bin";
        Utils::deleteWallet(wallet_name);
        Veylorah::Wallet *wallet = wmgr->createWallet(wallet_name, TESTNET_WALLET_PASS, WALLET_LANG, WALLET_NETWORK_TYPE);
        if (!wallet || wallet->status() != Veylorah::Wallet::Status_Ok)
        {
            std::cerr << "Failed to create wallet " << wallet_name;
            if (wallet)
            {
                std::cerr << ": " << wallet->errorString();
                wmgr->closeWallet(wallet);
            }
            std::cerr << std::endl;
            return 1;
        }
        configure_wallet(wallet);
        if (i == 5)
            miner_address = wallet->mainAddress();
        if (i == 6)
            pulse_miner_address = wallet->mainAddress();
        if (!wmgr->closeWallet(wallet))
        {
            std::cerr << "Failed to close wallet " << wallet_name << std::endl;
            return 1;
        }
    }

    std::cout << "miner_address=" << miner_address << std::endl;
    std::cout << "pulse_miner_address=" << pulse_miner_address << std::endl;
    return miner_address.empty() || pulse_miner_address.empty() ? 1 : 0;
}

struct WalletTest1 : public testing::Test
{
    Veylorah::WalletManager * wmgr;

    WalletTest1()
    {
        wmgr = Veylorah::WalletManagerFactory::getWalletManager();
    }


};


struct WalletTest2 : public testing::Test
{
    Veylorah::WalletManager * wmgr;

    WalletTest2()
    {
        wmgr = Veylorah::WalletManagerFactory::getWalletManager();
    }

};

TEST_F(WalletManagerTest, WalletManagerCreatesWallet)
{

    Veylorah::Wallet * wallet = wmgr->createWallet(WALLET_NAME, WALLET_PASS, WALLET_LANG, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(wallet->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(!wallet->seed().empty());
    std::vector<std::string> words;
    std::string seed = wallet->seed();
    boost::split(words, seed, boost::is_any_of(" "), boost::token_compress_on);
    ASSERT_TRUE(words.size() == 25);
    std::cout << "** seed: " << wallet->seed() << std::endl;
    ASSERT_FALSE(wallet->mainAddress().empty());
    std::cout << "** address: " << wallet->mainAddress() << std::endl;
    ASSERT_TRUE(wmgr->closeWallet(wallet));

}

TEST_F(WalletManagerTest, WalletManagerOpensWallet)
{

    Veylorah::Wallet * wallet1 = wmgr->createWallet(WALLET_NAME, WALLET_PASS, WALLET_LANG, WALLET_NETWORK_TYPE);
    std::string seed1 = wallet1->seed();
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
    Veylorah::Wallet * wallet2 = wmgr->openWallet(WALLET_NAME, WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(wallet2->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wallet2->seed() == seed1);
    std::cout << "** seed: " << wallet2->seed() << std::endl;
    ASSERT_TRUE(wmgr->closeWallet(wallet2));
}


TEST_F(WalletManagerTest, WalletMaxAmountAsString)
{
    LOG_PRINT_L3("max amount: " << Veylorah::Wallet::displayAmount(
                     Veylorah::Wallet::maximumAllowedAmount()));

}


TEST_F(WalletManagerTest, WalletAmountFromString)
{
    uint64_t amount = Veylorah::Wallet::amountFromString("18446740");
    ASSERT_TRUE(amount > 0);
    amount = Veylorah::Wallet::amountFromString("11000000000000");
    ASSERT_FALSE(amount > 0);
    amount = Veylorah::Wallet::amountFromString("0.0");
    ASSERT_FALSE(amount > 0);
    amount = Veylorah::Wallet::amountFromString("10.1");
    ASSERT_TRUE(amount > 0);

}

void open_wallet_helper(Veylorah::WalletManager *wmgr, Veylorah::Wallet **wallet, const std::string &pass, boost::mutex *mutex)
{
    if (mutex)
        mutex->lock();
    LOG_PRINT_L3("opening wallet in thread: " << boost::this_thread::get_id());
    *wallet = wmgr->openWallet(WALLET_NAME, pass, WALLET_NETWORK_TYPE);
    if (*wallet)
    {
        LOG_PRINT_L3("wallet address: " << (*wallet)->mainAddress());
        LOG_PRINT_L3("wallet status: " << (*wallet)->status());
    }
    LOG_PRINT_L3("closing wallet in thread: " << boost::this_thread::get_id());
    if (mutex)
        mutex->unlock();
}




//TEST_F(WalletManagerTest, WalletManagerOpensWalletWithPasswordAndReopenMultiThreaded)
//{
//    // create password protected wallet
//    std::string wallet_pass = "password";
//    std::string wrong_wallet_pass = "1111";
//    Veylorah::Wallet * wallet1 = wmgr->createWallet(WALLET_NAME, wallet_pass, WALLET_LANG, WALLET_NETWORK_TYPE);
//    std::string seed1 = wallet1->seed();
//    ASSERT_TRUE(wmgr->closeWallet(wallet1));

//    Veylorah::Wallet *wallet2 = nullptr;
//    Veylorah::Wallet *wallet3 = nullptr;

//    std::mutex mutex;
//    std::thread thread1(open_wallet, wmgr, &wallet2, wrong_wallet_pass, &mutex);
//    thread1.join();
//    ASSERT_TRUE(wallet2->status() != Veylorah::Wallet::Status_Ok);
//    ASSERT_TRUE(wmgr->closeWallet(wallet2));

//    std::thread thread2(open_wallet, wmgr, &wallet3, wallet_pass, &mutex);
//    thread2.join();

//    ASSERT_TRUE(wallet3->status() == Veylorah::Wallet::Status_Ok);
//    ASSERT_TRUE(wmgr->closeWallet(wallet3));
//}


TEST_F(WalletManagerTest, WalletManagerOpensWalletWithPasswordAndReopen)
{
    // create password protected wallet
    std::string wallet_pass = "password";
    std::string wrong_wallet_pass = "1111";
    Veylorah::Wallet * wallet1 = wmgr->createWallet(WALLET_NAME, wallet_pass, WALLET_LANG, WALLET_NETWORK_TYPE);
    std::string seed1 = wallet1->seed();
    ASSERT_TRUE(wmgr->closeWallet(wallet1));

    Veylorah::Wallet *wallet2 = nullptr;
    Veylorah::Wallet *wallet3 = nullptr;
    boost::mutex mutex;

    open_wallet_helper(wmgr, &wallet2, wrong_wallet_pass, nullptr);
    ASSERT_TRUE(wallet2 != nullptr);
    ASSERT_TRUE(wallet2->status() != Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wmgr->closeWallet(wallet2));

    open_wallet_helper(wmgr, &wallet3, wallet_pass, nullptr);
    ASSERT_TRUE(wallet3 != nullptr);
    ASSERT_TRUE(wallet3->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wmgr->closeWallet(wallet3));
}


TEST_F(WalletManagerTest, WalletManagerStoresWallet)
{

    Veylorah::Wallet * wallet1 = wmgr->createWallet(WALLET_NAME, WALLET_PASS, WALLET_LANG, WALLET_NETWORK_TYPE);
    std::string seed1 = wallet1->seed();
    wallet1->store("");
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
    Veylorah::Wallet * wallet2 = wmgr->openWallet(WALLET_NAME, WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(wallet2->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wallet2->seed() == seed1);
    ASSERT_TRUE(wmgr->closeWallet(wallet2));
}


TEST_F(WalletManagerTest, WalletManagerMovesWallet)
{

    Veylorah::Wallet * wallet1 = wmgr->createWallet(WALLET_NAME, WALLET_PASS, WALLET_LANG, WALLET_NETWORK_TYPE);
    // Wallet key files are only written into a directory owned by the user and not writable
    // by group or others, so move into a private directory and not the shared temp root.
    const boost::filesystem::path moved_dir =
            boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("veylorah-moved-%%%%-%%%%-%%%%");
    ASSERT_TRUE(boost::filesystem::create_directory(moved_dir));
    boost::filesystem::permissions(moved_dir, boost::filesystem::owner_all);
    const std::string WALLET_NAME_MOVED = (moved_dir / (std::string(WALLET_NAME) + ".moved")).string();
    std::string seed1 = wallet1->seed();
    ASSERT_TRUE(wallet1->store(WALLET_NAME_MOVED));
    ASSERT_TRUE(wmgr->closeWallet(wallet1));

    Veylorah::Wallet * wallet2 = wmgr->openWallet(WALLET_NAME_MOVED, WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(wallet2->filename() == WALLET_NAME_MOVED);
    ASSERT_TRUE(wallet2->keysFilename() == WALLET_NAME_MOVED + ".keys");
    ASSERT_TRUE(wallet2->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wallet2->seed() == seed1);
    ASSERT_TRUE(wmgr->closeWallet(wallet2));
    boost::filesystem::remove_all(moved_dir);
}


TEST_F(WalletManagerTest, WalletManagerChangesPassword)
{
    Veylorah::Wallet * wallet1 = wmgr->createWallet(WALLET_NAME, WALLET_PASS, WALLET_LANG, WALLET_NETWORK_TYPE);
    std::string seed1 = wallet1->seed();
    ASSERT_TRUE(wallet1->setPassword(WALLET_PASS2));
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
    Veylorah::Wallet * wallet2 = wmgr->openWallet(WALLET_NAME, WALLET_PASS2, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(wallet2->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wallet2->seed() == seed1);
    ASSERT_TRUE(wmgr->closeWallet(wallet2));
    Veylorah::Wallet * wallet3 = wmgr->openWallet(WALLET_NAME, WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_FALSE(wallet3->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wmgr->closeWallet(wallet3));
}



TEST_F(WalletManagerTest, WalletManagerRecoversWallet)
{
    Veylorah::Wallet * wallet1 = wmgr->createWallet(WALLET_NAME, WALLET_PASS, WALLET_LANG, WALLET_NETWORK_TYPE);
    std::string seed1 = wallet1->seed();
    std::string address1 = wallet1->mainAddress();
    ASSERT_FALSE(address1.empty());
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
    Utils::deleteWallet(WALLET_NAME);
    Veylorah::Wallet * wallet2 = wmgr->recoveryWallet(WALLET_NAME, seed1, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(wallet2->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wallet2->seed() == seed1);
    ASSERT_TRUE(wallet2->mainAddress() == address1);
    ASSERT_TRUE(wmgr->closeWallet(wallet2));
}

TEST_F(WalletManagerTest, WalletManagerStoresPasswordOfWalletRecoveredFromSeed)
{
    Veylorah::Wallet * wallet1 = wmgr->createWallet(WALLET_NAME, WALLET_PASS, WALLET_LANG, Veylorah::NetworkType::MAINNET);
    std::string seed1 = wallet1->seed();
    std::string address1 = wallet1->mainAddress();
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
    Utils::deleteWallet(WALLET_NAME);
    Veylorah::Wallet * wallet2 = wmgr->recoveryWallet(WALLET_NAME, WALLET_PASS, seed1, Veylorah::NetworkType::MAINNET, 0);
    ASSERT_TRUE(wallet2->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wallet2->mainAddress() == address1);
    ASSERT_TRUE(wallet2->store(WALLET_NAME_COPY));
    ASSERT_TRUE(wmgr->closeWallet(wallet2));
    Veylorah::Wallet * wallet3 = wmgr->openWallet(WALLET_NAME_COPY, WALLET_PASS, Veylorah::NetworkType::MAINNET);
    ASSERT_TRUE(wallet3->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wallet3->mainAddress() == address1);
    ASSERT_TRUE(wmgr->closeWallet(wallet3));
}

TEST_F(WalletManagerTest, WalletManagerStoresPasswordOfWalletRecoveredFromKeys)
{
    Veylorah::Wallet * wallet1 = wmgr->createWallet(WALLET_NAME, WALLET_PASS, WALLET_LANG, Veylorah::NetworkType::MAINNET);
    std::string address1 = wallet1->mainAddress();
    std::string viewkey1 = wallet1->secretViewKey();
    std::string spendkey1 = wallet1->secretSpendKey();
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
    Utils::deleteWallet(WALLET_NAME);
    Veylorah::Wallet * wallet2 = wmgr->createWalletFromKeys(WALLET_NAME, WALLET_PASS, WALLET_LANG, Veylorah::NetworkType::MAINNET, 0, address1, viewkey1, spendkey1);
    ASSERT_TRUE(wallet2->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wallet2->mainAddress() == address1);
    ASSERT_TRUE(wallet2->store(WALLET_NAME_COPY));
    ASSERT_TRUE(wmgr->closeWallet(wallet2));
    Veylorah::Wallet * wallet3 = wmgr->openWallet(WALLET_NAME_COPY, WALLET_PASS, Veylorah::NetworkType::MAINNET);
    ASSERT_TRUE(wallet3->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wallet3->mainAddress() == address1);
    ASSERT_TRUE(wmgr->closeWallet(wallet3));
}


TEST_F(WalletManagerTest, WalletManagerStoresWallet1)
{
    Veylorah::Wallet * wallet1 = wmgr->createWallet(WALLET_NAME, WALLET_PASS, WALLET_LANG, WALLET_NETWORK_TYPE);
    std::string seed1 = wallet1->seed();
    std::string address1 = wallet1->mainAddress();

    ASSERT_TRUE(wallet1->store(""));
    ASSERT_TRUE(wallet1->store(WALLET_NAME_COPY));
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
    Veylorah::Wallet * wallet2 = wmgr->openWallet(WALLET_NAME_COPY, WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(wallet2->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wallet2->seed() == seed1);
    ASSERT_TRUE(wallet2->mainAddress() == address1);
    ASSERT_TRUE(wmgr->closeWallet(wallet2));
}


TEST_F(WalletManagerTest, WalletManagerStoresWallet2)
{
    Veylorah::Wallet * wallet1 = wmgr->createWallet(WALLET_NAME, WALLET_PASS, WALLET_LANG, WALLET_NETWORK_TYPE);
    std::string seed1 = wallet1->seed();
    std::string address1 = wallet1->mainAddress();

    ASSERT_TRUE(wallet1->store(WALLET_NAME_WITH_DIR));
    ASSERT_TRUE(wmgr->closeWallet(wallet1));

    wallet1 = wmgr->openWallet(WALLET_NAME_WITH_DIR, WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(wallet1->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wallet1->seed() == seed1);
    ASSERT_TRUE(wallet1->mainAddress() == address1);
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
}


TEST_F(WalletManagerTest, WalletManagerStoresWallet3)
{
    Veylorah::Wallet * wallet1 = wmgr->createWallet(WALLET_NAME, WALLET_PASS, WALLET_LANG, WALLET_NETWORK_TYPE);
    std::string seed1 = wallet1->seed();
    std::string address1 = wallet1->mainAddress();
    const boost::filesystem::path parent = boost::filesystem::path(WALLET_NAME_WITH_DIR_NON_WRITABLE).parent_path();
    boost::filesystem::remove_all(parent);
    std::ofstream(parent.string()).close();

    ASSERT_FALSE(wallet1->store(WALLET_NAME_WITH_DIR_NON_WRITABLE));
    ASSERT_TRUE(wmgr->closeWallet(wallet1, false));

    wallet1 = wmgr->openWallet(WALLET_NAME_WITH_DIR_NON_WRITABLE, WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_FALSE(wallet1->status() == Veylorah::Wallet::Status_Ok);

    // "close" always returns true;
    ASSERT_TRUE(wmgr->closeWallet(wallet1));

    wallet1 = wmgr->openWallet(WALLET_NAME, WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(wallet1->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wallet1->seed() == seed1);
    ASSERT_TRUE(wallet1->mainAddress() == address1);
    ASSERT_TRUE(wmgr->closeWallet(wallet1));

}


TEST_F(WalletManagerTest, WalletManagerStoresWallet4)
{
    Veylorah::Wallet * wallet1 = wmgr->createWallet(WALLET_NAME, WALLET_PASS, WALLET_LANG, WALLET_NETWORK_TYPE);
    std::string seed1 = wallet1->seed();
    std::string address1 = wallet1->mainAddress();

    ASSERT_TRUE(wallet1->store(""));
    ASSERT_TRUE(wallet1->status() == Veylorah::Wallet::Status_Ok);

    ASSERT_TRUE(wallet1->store(""));
    ASSERT_TRUE(wallet1->status() == Veylorah::Wallet::Status_Ok);

    ASSERT_TRUE(wmgr->closeWallet(wallet1));

    wallet1 = wmgr->openWallet(WALLET_NAME, WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(wallet1->status() == Veylorah::Wallet::Status_Ok);
    ASSERT_TRUE(wallet1->seed() == seed1);
    ASSERT_TRUE(wallet1->mainAddress() == address1);
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
}




TEST_F(WalletManagerTest, WalletManagerFindsWallet)
{
    std::vector<std::string> wallets = wmgr->findWallets(WALLETS_ROOT_DIR);
    ASSERT_FALSE(wallets.empty());
    std::cout << "Found wallets: " << std::endl;
    for (auto wallet_path: wallets) {
        std::cout << wallet_path << std::endl;
    }
}

TEST_F(WalletManagerTest, WalletSubaddresses)
{
    Veylorah::Wallet * wallet = wmgr->createWallet(
            WALLET_NAME, WALLET_PASS, WALLET_LANG, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(wallet != nullptr);
    ASSERT_TRUE(wallet->status() == Veylorah::Wallet::Status_Ok);

    ASSERT_TRUE(wallet->numSubaddressAccounts() == 1);
    ASSERT_TRUE(wallet->numSubaddresses(0) == 1);
    ASSERT_TRUE(wallet->address(0, 0) == wallet->mainAddress());

    wallet->addSubaddress(0, "Savings");
    ASSERT_TRUE(wallet->numSubaddresses(0) == 2);
    ASSERT_TRUE(wallet->getSubaddressLabel(0, 1) == "Savings");
    ASSERT_TRUE(wallet->address(0, 1) != wallet->mainAddress());
    ASSERT_TRUE(Veylorah::Wallet::addressValid(wallet->address(0, 1), WALLET_NETWORK_TYPE));

    wallet->addSubaddressAccount("Account 1");
    ASSERT_TRUE(wallet->numSubaddressAccounts() == 2);
    ASSERT_TRUE(wallet->numSubaddresses(1) == 1);
    ASSERT_TRUE(wallet->getSubaddressLabel(1, 0) == "Account 1");
    ASSERT_TRUE(Veylorah::Wallet::addressValid(wallet->address(1, 0), WALLET_NETWORK_TYPE));

    Veylorah::Subaddress * subaddresses = wallet->subaddress();
    subaddresses->refresh(0);
    ASSERT_TRUE(subaddresses->getAll().size() == 2);
    ASSERT_TRUE(subaddresses->getAll()[1]->getAddress() == wallet->address(0, 1));
    ASSERT_TRUE(subaddresses->getAll()[1]->getLabel() == "Savings");

    subaddresses->setLabel(0, 1, "Spending");
    ASSERT_TRUE(wallet->getSubaddressLabel(0, 1) == "Spending");
    subaddresses->addRow(0, "Donations");
    ASSERT_TRUE(wallet->numSubaddresses(0) == 3);
    ASSERT_TRUE(subaddresses->getAll()[2]->getLabel() == "Donations");

    Veylorah::SubaddressAccount * accounts = wallet->subaddressAccount();
    accounts->refresh();
    ASSERT_TRUE(accounts->getAll().size() == 2);
    ASSERT_TRUE(accounts->getAll()[1]->getAddress() == wallet->address(1, 0));
    ASSERT_TRUE(accounts->getAll()[1]->getLabel() == "Account 1");

    accounts->setLabel(1, "Secondary");
    ASSERT_TRUE(wallet->getSubaddressLabel(1, 0) == "Secondary");
    accounts->addRow("Account 2");
    ASSERT_TRUE(wallet->numSubaddressAccounts() == 3);
    ASSERT_TRUE(accounts->getAll()[2]->getLabel() == "Account 2");

    ASSERT_TRUE(wmgr->closeWallet(wallet));
}


TEST_F(WalletTest1, WalletGeneratesPaymentId)
{
    std::string payment_id = Veylorah::Wallet::genPaymentId();
    ASSERT_TRUE(payment_id.length() == 16);
}


TEST_F(WalletTest1, WalletGeneratesIntegratedAddress)
{
    std::string payment_id = Veylorah::Wallet::genPaymentId();

    Veylorah::Wallet * wallet1 = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    std::string integrated_address = wallet1->integratedAddress(payment_id);
    ASSERT_TRUE(integrated_address.length() == 106);
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
}


TEST_F(WalletTest1, WalletShowsBalance)
{
    Veylorah::Wallet * wallet1 = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(init_wallet(wallet1));
    ASSERT_TRUE(wallet1->refresh());
    ASSERT_TRUE(wallet1->balance(0) > 0);
    ASSERT_TRUE(wallet1->unlockedBalance(0) > 0);

    uint64_t balance1 = wallet1->balance(0);
    uint64_t unlockedBalance1 = wallet1->unlockedBalance(0);
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
    Veylorah::Wallet * wallet2 = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    configure_wallet(wallet2);

    ASSERT_TRUE(balance1 == wallet2->balance(0));
    std::cout << "wallet balance: " << wallet2->balance(0) << std::endl;
    ASSERT_TRUE(unlockedBalance1 == wallet2->unlockedBalance(0));
    std::cout << "wallet unlocked balance: " << wallet2->unlockedBalance(0) << std::endl;
    ASSERT_TRUE(wmgr->closeWallet(wallet2));
}

TEST_F(WalletTest1, WalletReturnsCurrentBlockHeight)
{
    Veylorah::Wallet * wallet1 = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(wallet1->blockChainHeight() > 0);
    wmgr->closeWallet(wallet1);
}


TEST_F(WalletTest1, WalletReturnsDaemonBlockHeight)
{
    Veylorah::Wallet * wallet1 = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    // wallet not connected to daemon
    configure_wallet(wallet1);
    ASSERT_TRUE(wallet1->daemonBlockChainHeight() == 0);
    ASSERT_TRUE(wallet1->status() == Veylorah::Wallet::Status_Ok);
    wmgr->closeWallet(wallet1);

    wallet1 = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    // wallet connected to daemon
    init_wallet(wallet1);
    ASSERT_TRUE(wallet1->refresh());
    ASSERT_TRUE(wallet1->daemonBlockChainHeight() > 0);
    std::cout << "daemonBlockChainHeight: " << wallet1->daemonBlockChainHeight() << std::endl;
    wmgr->closeWallet(wallet1);
}


TEST_F(WalletTest1, WalletRefresh)
{

    std::cout << "Opening wallet: " << CURRENT_SRC_WALLET << std::endl;
    Veylorah::Wallet * wallet1 = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    // make sure testnet daemon is running
    std::cout << "connecting to daemon: " << DAEMON_ADDRESS << std::endl;
    ASSERT_TRUE(init_wallet(wallet1));
    ASSERT_TRUE(wallet1->refresh());
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
}

TEST_F(WalletTest1, WalletConvertsToString)
{
    std::string strAmount = Veylorah::Wallet::displayAmount(AMOUNT_5XMR);
    ASSERT_TRUE(AMOUNT_5XMR == Veylorah::Wallet::amountFromString(strAmount));

    ASSERT_TRUE(AMOUNT_5XMR == Veylorah::Wallet::amountFromDouble(5.0));
    ASSERT_TRUE(AMOUNT_10XMR == Veylorah::Wallet::amountFromDouble(10.0));
    ASSERT_TRUE(AMOUNT_1XMR == Veylorah::Wallet::amountFromDouble(1.0));

}



TEST_F(WalletTest1, WalletTransaction)

{
    Veylorah::Wallet * wallet1 = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    // make sure testnet daemon is running
    ASSERT_TRUE(init_wallet(wallet1));
    ASSERT_TRUE(wallet1->refresh());
    uint64_t balance = wallet1->balance(0);
    ASSERT_TRUE(wallet1->status() == Veylorah::PendingTransaction::Status_Ok);

    std::string recepient_address = Utils::get_wallet_address(CURRENT_DST_WALLET, TESTNET_WALLET_PASS);
    const int MIXIN_COUNT = 4;


    Veylorah::PendingTransaction * transaction = wallet1->createTransaction(recepient_address,
                                                                             PAYMENT_ID_EMPTY,
                                                                             AMOUNT_10XMR,
                                                                             MIXIN_COUNT,
                                                                             Veylorah::PendingTransaction::Priority_Medium,
                                                                             0,
                                                                             std::set<uint32_t>{});
    ASSERT_TRUE(transaction->status() == Veylorah::PendingTransaction::Status_Ok);
    wallet1->refresh();

    ASSERT_TRUE(wallet1->balance(0) == balance);
    ASSERT_TRUE(transaction->amount() == AMOUNT_10XMR);
    ASSERT_TRUE(transaction->commit());
    ASSERT_FALSE(wallet1->balance(0) == balance);
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
}

TEST_F(WalletTest1, WalletTransactionWithMixin)
{

    std::vector<int> mixins;
    // 2,3,4,5,6,7,8,9,10,15,20,25 can we do it like that?
    mixins.push_back(2); mixins.push_back(3); mixins.push_back(4); mixins.push_back(5); mixins.push_back(6);
    mixins.push_back(7); mixins.push_back(8); mixins.push_back(9); mixins.push_back(10); mixins.push_back(15);
    mixins.push_back(20); mixins.push_back(25);


    std::string payment_id = "";

    Veylorah::Wallet * wallet1 = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);


    // make sure testnet daemon is running
    ASSERT_TRUE(init_wallet(wallet1));
    ASSERT_TRUE(wallet1->refresh());
    uint64_t balance = wallet1->balance(0);
    ASSERT_TRUE(wallet1->status() == Veylorah::PendingTransaction::Status_Ok);

    std::string recepient_address = Utils::get_wallet_address(CURRENT_DST_WALLET, TESTNET_WALLET_PASS);
    for (auto mixin : mixins) {
        std::cerr << "Transaction mixin count: " << mixin << std::endl;
	
        Veylorah::PendingTransaction * transaction = wallet1->createTransaction(
                    recepient_address, payment_id, AMOUNT_5XMR, mixin, Veylorah::PendingTransaction::Priority_Medium, 0, std::set<uint32_t>{});

        std::cerr << "Transaction status: " << transaction->status() << std::endl;
        std::cerr << "Transaction fee: " << Veylorah::Wallet::displayAmount(transaction->fee()) << std::endl;
        std::cerr << "Transaction error: " << transaction->errorString() << std::endl;
        ASSERT_TRUE(transaction->status() == Veylorah::PendingTransaction::Status_Ok);
        wallet1->disposeTransaction(transaction);
    }

    wallet1->refresh();

    ASSERT_TRUE(wallet1->balance(0) == balance);
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
}

TEST_F(WalletTest1, WalletTransactionWithPriority)
{

    std::string payment_id = "";

    Veylorah::Wallet * wallet1 = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);

    // make sure testnet daemon is running
    ASSERT_TRUE(init_wallet(wallet1));
    ASSERT_TRUE(wallet1->refresh());
    uint64_t balance = wallet1->balance(0);
    ASSERT_TRUE(wallet1->status() == Veylorah::PendingTransaction::Status_Ok);

    std::string recepient_address = Utils::get_wallet_address(CURRENT_DST_WALLET, TESTNET_WALLET_PASS);
    uint32_t mixin = 2;
    uint64_t fee   = 0;

    std::vector<Veylorah::PendingTransaction::Priority> priorities =  {
         Veylorah::PendingTransaction::Priority_Low,
         Veylorah::PendingTransaction::Priority_Medium,
         Veylorah::PendingTransaction::Priority_High
    };

    for (auto it = priorities.begin(); it != priorities.end(); ++it) {
        std::cerr << "Transaction priority: " << *it << std::endl;
	
        Veylorah::PendingTransaction * transaction = wallet1->createTransaction(
                    recepient_address, payment_id, AMOUNT_5XMR, mixin, *it, 0, std::set<uint32_t>{});
        std::cerr << "Transaction status: " << transaction->status() << std::endl;
        std::cerr << "Transaction fee: " << Veylorah::Wallet::displayAmount(transaction->fee()) << std::endl;
        std::cerr << "Transaction error: " << transaction->errorString() << std::endl;
        ASSERT_TRUE(transaction->fee() > fee);
        ASSERT_TRUE(transaction->status() == Veylorah::PendingTransaction::Status_Ok);
        fee = transaction->fee();
        wallet1->disposeTransaction(transaction);
    }
    wallet1->refresh();
    ASSERT_TRUE(wallet1->balance(0) == balance);
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
}



TEST_F(WalletTest1, WalletHistory)
{
    Veylorah::Wallet * wallet1 = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    // make sure testnet daemon is running
    ASSERT_TRUE(init_wallet(wallet1));
    ASSERT_TRUE(wallet1->refresh());
    Veylorah::TransactionHistory * history = wallet1->history();
    history->refresh();
    ASSERT_TRUE(history->count() > 0);


    for (auto t: history->getAll()) {
        ASSERT_TRUE(t != nullptr);
        Utils::print_transaction(t);
    }
    ASSERT_TRUE(wmgr->closeWallet(wallet1));
}

TEST_F(WalletTest1, WalletTransactionAndHistory)
{
    return;
    Veylorah::Wallet * wallet_src = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    // make sure testnet daemon is running
    ASSERT_TRUE(init_wallet(wallet_src));
    ASSERT_TRUE(wallet_src->refresh());
    Veylorah::TransactionHistory * history = wallet_src->history();
    history->refresh();
    ASSERT_TRUE(history->count() > 0);
    size_t count1 = history->count();

    std::cout << "**** Transactions before transfer (" << count1 << ")" << std::endl;
    for (auto t: history->getAll()) {
        ASSERT_TRUE(t != nullptr);
        Utils::print_transaction(t);
    }

    std::string wallet4_addr = Utils::get_wallet_address(CURRENT_DST_WALLET, TESTNET_WALLET_PASS);


    Veylorah::PendingTransaction * tx = wallet_src->createTransaction(wallet4_addr,
                                                                       PAYMENT_ID_EMPTY,
                                                                       AMOUNT_10XMR * 5, 1, Veylorah::PendingTransaction::Priority_Medium, 0, std::set<uint32_t>{});

    ASSERT_TRUE(tx->status() == Veylorah::PendingTransaction::Status_Ok);
    ASSERT_TRUE(tx->commit());
    history = wallet_src->history();
    history->refresh();
    ASSERT_TRUE(count1 != history->count());

    std::cout << "**** Transactions after transfer (" << history->count() << ")" << std::endl;
    for (auto t: history->getAll()) {
        ASSERT_TRUE(t != nullptr);
        Utils::print_transaction(t);
    }
}


TEST_F(WalletTest1, WalletTransactionWithPaymentId)
{

    Veylorah::Wallet * wallet_src = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    // make sure testnet daemon is running
    ASSERT_TRUE(init_wallet(wallet_src));
    ASSERT_TRUE(wallet_src->refresh());
    Veylorah::TransactionHistory * history = wallet_src->history();
    history->refresh();
    ASSERT_TRUE(history->count() > 0);
    size_t count1 = history->count();

    std::cout << "**** Transactions before transfer (" << count1 << ")" << std::endl;
    for (auto t: history->getAll()) {
        ASSERT_TRUE(t != nullptr);
        Utils::print_transaction(t);
    }

    std::string payment_id = Veylorah::Wallet::genPaymentId();
    ASSERT_TRUE(payment_id.length() == 16);
    Veylorah::Wallet * wallet_dst = wmgr->openWallet(CURRENT_DST_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(wallet_dst != nullptr);
    std::string integrated_address = wallet_dst->integratedAddress(payment_id);
    ASSERT_FALSE(integrated_address.empty());
    ASSERT_TRUE(wmgr->closeWallet(wallet_dst));

    Veylorah::PendingTransaction * tx = wallet_src->createTransaction(integrated_address,
                                                                       PAYMENT_ID_EMPTY,
                                                                       AMOUNT_1XMR, 1, Veylorah::PendingTransaction::Priority_Medium, 0, std::set<uint32_t>{});

    std::cerr << "Transaction status: " << tx->status() << std::endl;
    std::cerr << "Transaction fee: " << Veylorah::Wallet::displayAmount(tx->fee()) << std::endl;
    std::cerr << "Transaction error: " << tx->errorString() << std::endl;
    ASSERT_TRUE(tx->status() == Veylorah::PendingTransaction::Status_Ok);
    ASSERT_TRUE(tx->commit());
    history = wallet_src->history();
    history->refresh();
    ASSERT_TRUE(count1 != history->count());

    bool payment_id_in_history = false;

    std::cout << "**** Transactions after transfer (" << history->count() << ")" << std::endl;
    for (auto t: history->getAll()) {
        ASSERT_TRUE(t != nullptr);
        Utils::print_transaction(t);
        if (t->paymentId() == payment_id) {
            payment_id_in_history = true;
        }
    }

    ASSERT_TRUE(payment_id_in_history);
    ASSERT_TRUE(wmgr->closeWallet(wallet_src));
}

TEST_F(WalletTest1, WalletTransactionMultDestWithPaymentId)
{
    Veylorah::Wallet * wallet_src = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(init_wallet(wallet_src));
    ASSERT_TRUE(wallet_src->refresh());
    Veylorah::TransactionHistory * history = wallet_src->history();
    history->refresh();
    size_t count = history->count();

    std::string payment_id = Veylorah::Wallet::genPaymentId();
    ASSERT_TRUE(payment_id.length() == 16);
    Veylorah::Wallet * wallet_dst = wmgr->openWallet(CURRENT_DST_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(wallet_dst != nullptr);
    const std::string destination_address = wallet_dst->mainAddress();
    std::string integrated_address = wallet_dst->integratedAddress(payment_id);
    ASSERT_FALSE(integrated_address.empty());
    ASSERT_TRUE(wmgr->closeWallet(wallet_dst));

    const std::vector<std::string> destinations{integrated_address, wallet_src->mainAddress()};
    const std::vector<std::string> recipient_addresses{destination_address, wallet_src->mainAddress()};
    const std::vector<uint64_t> amounts{AMOUNT_1XMR, AMOUNT_1XMR};
    const std::string unsigned_tx_filename = "unsigned-multi-destination-with-payment-id";
    boost::filesystem::remove(unsigned_tx_filename);
    Veylorah::PendingTransaction * tx = wallet_src->createTransactionMultDest(
            destinations, PAYMENT_ID_EMPTY, amounts, 1,
            Veylorah::PendingTransaction::Priority_Medium, 0, std::set<uint32_t>{});

    std::cerr << "Transaction status: " << tx->status() << std::endl;
    std::cerr << "Transaction fee: " << Veylorah::Wallet::displayAmount(tx->fee()) << std::endl;
    std::cerr << "Transaction error: " << tx->errorString() << std::endl;
    ASSERT_TRUE(tx->status() == Veylorah::PendingTransaction::Status_Ok);
    ASSERT_TRUE(tx->commit(unsigned_tx_filename)) << tx->errorString();

    Veylorah::UnsignedTransaction * unsigned_transaction = wallet_src->loadUnsignedTx(unsigned_tx_filename);
    ASSERT_EQ(Veylorah::UnsignedTransaction::Status_Ok, unsigned_transaction->status()) << unsigned_transaction->errorString();
    ASSERT_EQ(1, unsigned_transaction->txCount());
    EXPECT_EQ(amounts, unsigned_transaction->amount());
    EXPECT_EQ(recipient_addresses, unsigned_transaction->recipientAddress());

    delete unsigned_transaction;
    boost::filesystem::remove(unsigned_tx_filename);
    ASSERT_TRUE(tx->commit());
    history->refresh();
    ASSERT_TRUE(count != history->count());

    bool payment_id_in_history = false;
    for (auto t: history->getAll()) {
        ASSERT_TRUE(t != nullptr);
        if (t->paymentId() == payment_id) {
            payment_id_in_history = true;
        }
    }
    ASSERT_TRUE(payment_id_in_history);
    ASSERT_TRUE(wmgr->closeWallet(wallet_src));
}


struct MyWalletListener : public Veylorah::WalletListener
{

    Veylorah::Wallet * wallet;
    uint64_t total_tx;
    uint64_t total_rx;
    boost::mutex  mutex;
    boost::condition_variable cv_send;
    boost::condition_variable cv_receive;
    boost::condition_variable cv_update;
    boost::condition_variable cv_refresh;
    boost::condition_variable cv_newblock;
    bool send_triggered;
    bool receive_triggered;
    bool newblock_triggered;
    bool update_triggered;
    bool refresh_triggered;



    MyWalletListener(Veylorah::Wallet * wallet)
        : total_tx(0), total_rx(0)
    {
        reset();

        this->wallet = wallet;
        this->wallet->setListener(this);
    }

    void reset()
    {
        send_triggered = receive_triggered = newblock_triggered = update_triggered = refresh_triggered = false;
    }

    virtual void moneySpent(const string &txId, uint64_t amount)
    {
        std::cerr << "wallet: " << wallet->mainAddress() << "**** just spent money ("
                  << txId  << ", " << wallet->displayAmount(amount) << ")" << std::endl;
        total_tx += amount;
        send_triggered = true;
        cv_send.notify_one();
    }

    virtual void moneyReceived(const string &txId, uint64_t amount)
    {
        std::cout << "wallet: " << wallet->mainAddress() << "**** just received money ("
                  << txId  << ", " << wallet->displayAmount(amount) << ")" << std::endl;
        total_rx += amount;
        receive_triggered = true;
        cv_receive.notify_one();
    }

    virtual void unconfirmedMoneyReceived(const string &txId, uint64_t amount)
    {
        std::cout << "wallet: " << wallet->mainAddress() << "**** just received unconfirmed money ("
                  << txId  << ", " << wallet->displayAmount(amount) << ")" << std::endl;
        // Don't trigger receive until tx is mined
        // total_rx += amount;
        // receive_triggered = true;
        // cv_receive.notify_one();
    }

    virtual void newBlock(uint64_t height)
    {
//        std::cout << "wallet: " << wallet->mainAddress()
//                  <<", new block received, blockHeight: " << height << std::endl;
        static int bc_height = wallet->daemonBlockChainHeight();
        std::cout << height
                  << " / " << bc_height/* 0*/
                  << std::endl;
        newblock_triggered = true;
        cv_newblock.notify_one();
    }

    virtual void updated()
    {
        std::cout << __FUNCTION__ << "Wallet updated";
        update_triggered = true;
        cv_update.notify_one();
    }

    virtual void refreshed()
    {
        std::cout << __FUNCTION__ <<  "Wallet refreshed";
        refresh_triggered = true;
        cv_refresh.notify_one();
    }

};




TEST_F(WalletTest2, WalletCallBackRefreshedSync)
{

    Veylorah::Wallet * wallet_src = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    MyWalletListener * wallet_src_listener = new MyWalletListener(wallet_src);
    ASSERT_TRUE(init_wallet(wallet_src));
    ASSERT_TRUE(wallet_src->connected());
    wallet_src_listener->reset();
    ASSERT_TRUE(wallet_src->refresh());
    ASSERT_TRUE(wallet_src_listener->refresh_triggered);
    wmgr->closeWallet(wallet_src);
}




TEST_F(WalletTest2, WalletCallBackRefreshedAsync)
{

    Veylorah::Wallet * wallet_src = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    MyWalletListener * wallet_src_listener = new MyWalletListener(wallet_src);

    boost::chrono::seconds wait_for = boost::chrono::seconds(20);
    boost::unique_lock<boost::mutex> lock (wallet_src_listener->mutex);
    init_wallet(wallet_src);
    wallet_src->startRefresh();
    std::cerr << "TEST: waiting on refresh lock...\n";
    wallet_src_listener->cv_refresh.wait_for(lock, wait_for);
    std::cerr << "TEST: refresh lock acquired...\n";
    ASSERT_TRUE(wallet_src_listener->refresh_triggered);
    ASSERT_TRUE(wallet_src->connected());
    std::cerr << "TEST: closing wallet...\n";
    wallet_src->pauseRefresh();
    wallet_src->stop();
    wmgr->closeWallet(wallet_src);
}




TEST_F(WalletTest2, WalletCallbackSent)
{

    Veylorah::Wallet * wallet_src = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    // make sure testnet daemon is running
    ASSERT_TRUE(init_wallet(wallet_src));
    ASSERT_TRUE(wallet_src->refresh());
    MyWalletListener * wallet_src_listener = new MyWalletListener(wallet_src);
    uint64_t balance = wallet_src->balance(0);
    std::cout << "** Balance: " << wallet_src->displayAmount(wallet_src->balance(0)) <<  std::endl;
    Veylorah::Wallet * wallet_dst = wmgr->openWallet(CURRENT_DST_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);

    uint64_t amount = AMOUNT_1XMR * 5;
    std::cout << "** Sending " << Veylorah::Wallet::displayAmount(amount) << " to " << wallet_dst->mainAddress();


    Veylorah::PendingTransaction * tx = wallet_src->createTransaction(wallet_dst->mainAddress(),
                                                                       PAYMENT_ID_EMPTY,
                                                                       amount, 1, Veylorah::PendingTransaction::Priority_Medium, 0, std::set<uint32_t>{});
    std::cout << "** Committing transaction: " << Veylorah::Wallet::displayAmount(tx->amount())
              << " with fee: " << Veylorah::Wallet::displayAmount(tx->fee());

    ASSERT_TRUE(tx->status() == Veylorah::PendingTransaction::Status_Ok);
    ASSERT_TRUE(tx->commit());

    wallet_src->startRefresh();
    boost::chrono::seconds wait_for = boost::chrono::seconds(20);
    boost::unique_lock<boost::mutex> lock (wallet_src_listener->mutex);
    std::cerr << "TEST: waiting on send lock...\n";
    wallet_src_listener->cv_send.wait_for(lock, wait_for);
    std::cerr << "TEST: send lock acquired...\n";
    ASSERT_TRUE(wallet_src_listener->send_triggered);
    ASSERT_TRUE(wallet_src_listener->update_triggered);
    std::cout << "** Balance: " << wallet_src->displayAmount(wallet_src->balance(0)) <<  std::endl;
    ASSERT_TRUE(wallet_src->balance(0) < balance);
    wallet_src->pauseRefresh();
    wallet_src->stop();
    ASSERT_TRUE(wallet_src_listener->cv_refresh.wait_for(lock, wait_for,
        [wallet_src_listener] { return wallet_src_listener->refresh_triggered; }));
    wmgr->closeWallet(wallet_src);
    wmgr->closeWallet(wallet_dst);
}


TEST_F(WalletTest2, WalletCallbackReceived)
{

    Veylorah::Wallet * wallet_src = wmgr->openWallet(CURRENT_SRC_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    // make sure testnet daemon is running
    ASSERT_TRUE(init_wallet(wallet_src));
    ASSERT_TRUE(wallet_src->refresh());
    std::cout << "** Balance src1: " << wallet_src->displayAmount(wallet_src->balance(0)) <<  std::endl;

    Veylorah::Wallet * wallet_dst = wmgr->openWallet(CURRENT_DST_WALLET, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    ASSERT_TRUE(init_wallet(wallet_dst));
    ASSERT_TRUE(wallet_dst->refresh());
    uint64_t balance = wallet_dst->balance(0);
    std::cout << "** Balance dst1: " << wallet_dst->displayAmount(wallet_dst->balance(0)) <<  std::endl;
    std::unique_ptr<MyWalletListener> wallet_dst_listener (new MyWalletListener(wallet_dst));

    uint64_t amount = AMOUNT_1XMR * 5;
    std::cout << "** Sending " << Veylorah::Wallet::displayAmount(amount) << " to " << wallet_dst->mainAddress();
    Veylorah::PendingTransaction * tx = wallet_src->createTransaction(wallet_dst->mainAddress(),
                                                                       PAYMENT_ID_EMPTY,
                                                                       amount, 1, Veylorah::PendingTransaction::Priority_Medium, 0, std::set<uint32_t>{});

    std::cout << "** Committing transaction: " << Veylorah::Wallet::displayAmount(tx->amount())
              << " with fee: " << Veylorah::Wallet::displayAmount(tx->fee());

    ASSERT_TRUE(tx->status() == Veylorah::PendingTransaction::Status_Ok);
    ASSERT_TRUE(tx->commit());

    wallet_dst->startRefresh();
    boost::chrono::seconds wait_for = boost::chrono::seconds(20);
    boost::unique_lock<boost::mutex> lock (wallet_dst_listener->mutex);
    std::cerr << "TEST: waiting on receive lock...\n";
    wallet_dst_listener->cv_receive.wait_for(lock, wait_for);
    std::cerr << "TEST: receive lock acquired...\n";
    ASSERT_TRUE(wallet_dst_listener->receive_triggered);
    ASSERT_TRUE(wallet_dst_listener->update_triggered);

    // The callback is made while the block is still being processed, so the new balance can
    // become visible a little later. Wait for it, within the same limit.
    const auto balance_deadline = boost::chrono::steady_clock::now() + wait_for;
    while (wallet_dst->balance(0) <= balance && boost::chrono::steady_clock::now() < balance_deadline)
        boost::this_thread::sleep_for(boost::chrono::milliseconds(100));

    std::cout << "** Balance src2: " << wallet_dst->displayAmount(wallet_src->balance(0)) <<  std::endl;
    std::cout << "** Balance dst2: " << wallet_dst->displayAmount(wallet_dst->balance(0)) <<  std::endl;

    ASSERT_TRUE(wallet_dst->balance(0) > balance);

    wallet_dst->pauseRefresh();
    wallet_dst->stop();
    ASSERT_TRUE(wallet_dst_listener->cv_refresh.wait_for(lock, wait_for,
        [&wallet_dst_listener] { return wallet_dst_listener->refresh_triggered; }));
    wmgr->closeWallet(wallet_src);
    wmgr->closeWallet(wallet_dst);
}



TEST_F(WalletTest2, WalletCallbackNewBlock)
{

    Veylorah::Wallet * wallet_src = wmgr->openWallet(TESTNET_WALLET5_NAME, TESTNET_WALLET_PASS, WALLET_NETWORK_TYPE);
    // make sure testnet daemon is running
    ASSERT_TRUE(init_wallet(wallet_src));
    ASSERT_TRUE(wallet_src->refresh());
    uint64_t bc1 = wallet_src->blockChainHeight();
    std::cout << "** Block height: " << bc1 << std::endl;


    std::unique_ptr<MyWalletListener> wallet_listener (new MyWalletListener(wallet_src));

    wallet_src->startRefresh();
    boost::chrono::seconds wait_for = boost::chrono::seconds(20);
    boost::unique_lock<boost::mutex> lock (wallet_listener->mutex);
    std::cerr << "TEST: waiting on newblock lock...\n";
    wallet_listener->cv_newblock.wait_for(lock, wait_for);
    std::cerr << "TEST: newblock lock acquired...\n";
    ASSERT_TRUE(wallet_listener->newblock_triggered);
    uint64_t bc2 = wallet_src->blockChainHeight();
    std::cout << "** Block height: " << bc2 << std::endl;
    ASSERT_TRUE(bc2 > bc1);
    wallet_src->pauseRefresh();
    wallet_src->stop();
    ASSERT_TRUE(wallet_listener->cv_refresh.wait_for(lock, wait_for,
        [&wallet_listener] { return wallet_listener->refresh_triggered; }));
    wmgr->closeWallet(wallet_src);

}

int main(int argc, char** argv)
{
    TRY_ENTRY();

    tools::on_startup();
    // The CTest wrapper runs these tests against a fresh fakechain daemon.

    const char *daemon_addr = std::getenv("DAEMON_ADDRESS");
    if (daemon_addr && daemon_addr[0])
    {
        DAEMON_ADDRESS = daemon_addr;
    }
    else
    {
        std::cerr << "DAEMON_ADDRESS must be set" << std::endl;
        return 1;
    }

    const char * ring_database_dir = std::getenv("LIBWALLET_API_TESTS_RINGDB_DIR");
    if (ring_database_dir) {
        RING_DATABASE_DIR = ring_database_dir;
    }



    const char * wallets_root_dir = std::getenv("WALLETS_ROOT_DIR");
    if (wallets_root_dir) {
        WALLETS_ROOT_DIR = wallets_root_dir;
    }


    TESTNET_WALLET1_NAME = WALLETS_ROOT_DIR + "/wallet_01.bin";
    TESTNET_WALLET2_NAME = WALLETS_ROOT_DIR + "/wallet_02.bin";
    TESTNET_WALLET3_NAME = WALLETS_ROOT_DIR + "/wallet_03.bin";
    TESTNET_WALLET4_NAME = WALLETS_ROOT_DIR + "/wallet_04.bin";
    TESTNET_WALLET5_NAME = WALLETS_ROOT_DIR + "/wallet_05.bin";
    TESTNET_WALLET6_NAME = WALLETS_ROOT_DIR + "/wallet_06.bin";

    CURRENT_SRC_WALLET = TESTNET_WALLET5_NAME;
    CURRENT_DST_WALLET = TESTNET_WALLET1_NAME;

    for (int i = 1; i < argc; ++i)
    {
        if (strcmp(argv[i], "--generate-test-wallets") == 0)
            return generate_test_wallets();
    }

    ::testing::InitGoogleTest(&argc, argv);
    Veylorah::WalletManagerFactory::setLogLevel(Veylorah::WalletManagerFactory::LogLevel_Max);
    return RUN_ALL_TESTS();
    CATCH_ENTRY_L0("main", 1);
}
