// What Go makes of each claim on standard input: "bundle host seconds chain", with the chain's
// certificates as hex with commas between. It prints accepted or refused.
package main

import (
	"bufio"
	"crypto/x509"
	"encoding/hex"
	"fmt"
	"os"
	"strconv"
	"strings"
	"time"
)

func accepts(bundle, host, seconds, chain string) bool {
	roots, others := x509.NewCertPool(), x509.NewCertPool()
	text, err := os.ReadFile(bundle)
	if err != nil {
		panic(err)
	}
	roots.AppendCertsFromPEM(text)
	var server *x509.Certificate
	for place, written := range strings.Split(chain, ",") {
		der, _ := hex.DecodeString(written)
		certificate, err := x509.ParseCertificate(der)
		if place == 0 {
			if err != nil {
				return false
			}
			server = certificate
		} else if err == nil {
			others.AddCert(certificate)
		}
	}
	now, _ := strconv.ParseInt(seconds, 10, 64)
	host = strings.TrimSuffix(host, ".")
	if strings.Contains(host, ":") {
		host = "[" + host + "]"
	}
	_, err = server.Verify(x509.VerifyOptions{DNSName: host, Roots: roots, Intermediates: others, CurrentTime: time.Unix(now, 0)})
	return err == nil
}

func main() {
	lines := bufio.NewScanner(os.Stdin)
	lines.Buffer(nil, 1<<26)
	for lines.Scan() {
		fields := strings.Split(lines.Text(), " ")
		if accepts(fields[0], fields[1], fields[2], fields[3]) {
			fmt.Println("accepted")
		} else {
			fmt.Println("refused")
		}
	}
}
