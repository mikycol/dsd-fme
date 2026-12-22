#ifndef DMR_SNAPSHOT_H
#define DMR_SNAPSHOT_H
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

// Serialize the same bounded numeric fields as DMR_STATS. Never write in place.
static int dmr_snapshot(const char *path, char *metrics)
{
  char temp[4096], stamp[32];
  size_t n=strlen(path);
  if(n<5 || strcmp(path+n-5,".json")) { errno=EINVAL; return -1; }
  time_t now=time(NULL);
  struct tm utc;
  int len=snprintf(temp,sizeof temp,"%s.tmp.XXXXXX",path);
  if(len<0 || (size_t)len>=sizeof temp) { errno=ENAMETOOLONG; return -1; }
  if(!gmtime_r(&now,&utc) || !strftime(stamp,sizeof stamp,"%Y-%m-%dT%H:%M:%SZ",&utc))
    return -1;
  int fd=mkstemp(temp);
  if(fd<0) return -1;
  FILE *fp=fdopen(fd,"w");
  if(!fp) {
    int saved=errno;
    close(fd);
    unlink(temp);
    errno=saved;
    return -1;
  }
  int ok=fchmod(fd,0644)==0 &&
    fprintf(fp,"{\"timestamp\":\"%s\",\"values\":{",stamp)>0;
  char *save=NULL;
  const char *comma="";
  for(char *p=strtok_r(metrics," ",&save); ok && p; p=strtok_r(NULL," ",&save)) {
    char *value=strchr(p,'=');
    if(!value) { errno=EINVAL; ok=0; break; }
    *value++=0;
    if(!strcmp(value,"na")) value="null";
    else {
      // Numeric locale may use a decimal comma.
      char *point=strchr(value,',');
      if(point) *point='.';
      if(!*value || value[strspn(value,"0123456789.-")]) { errno=EINVAL; ok=0; break; }
    }
    ok=fprintf(fp,"%s\"%s\":%s",comma,p,value)>0;
    comma=",";
  }
  if(ok) ok=fputs("}}\n",fp)>=0;
  if(fclose(fp)) ok=0;
  if(ok && rename(temp,path)==0) return 0;
  int saved=errno;
  unlink(temp);
  errno=saved;
  return -1;
}
#endif
