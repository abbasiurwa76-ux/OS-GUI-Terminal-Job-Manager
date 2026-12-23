// Owner: Farooq, 242751
#pragma once
#include <functional>
#include <string>
class History;
int runScheduledBatch(const std::string& filename,const std::string& policy,
                      History& history,const std::string& projectRoot,
                      const std::function<void()>& processEvents);
